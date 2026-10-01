using System.Text.Json;
using System.Net;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Text;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

internal static class Program
{
    [STAThread]
    private static void Main(string[] args)
    {
        if (args.Length != 1) throw new ArgumentException("Provide the Tarou extension folder.");
        ApplicationConfiguration.Initialize();
        var temp = Path.Combine(Path.GetTempPath(), "Grancypher-Tarou-Probe-" + Guid.NewGuid().ToString("N"));
        var folder = Path.Combine(temp, "extension");
        Copy(args[0], folder);
        TarouCompatibilityService.Prepare(new BrowserExtensionEntry { Name = "Tarou", FolderPath = folder });
        Application.Run(new ProbeForm(folder, Path.Combine(temp, "profile")));
    }

    private static void Copy(string source, string target)
    {
        Directory.CreateDirectory(target);
        foreach (var file in Directory.GetFiles(source)) File.Copy(file, Path.Combine(target, Path.GetFileName(file)));
        foreach (var directory in Directory.GetDirectories(source)) Copy(directory, Path.Combine(target, Path.GetFileName(directory)));
    }

    private sealed class ProbeForm : Form
    {
        private readonly WebView2 _view = new() { Dock = DockStyle.Fill };
        public ProbeForm(string folder, string profile)
        {
            Controls.Add(_view);
            Shown += async (_, _) =>
            {
                try
                {
                    var environment = await CoreWebView2Environment.CreateAsync(null, profile,
                        new CoreWebView2EnvironmentOptions { AreBrowserExtensionsEnabled = true });
                    await _view.EnsureCoreWebView2Async(environment);
                    var core = _view.CoreWebView2;
                    var extension = await core.Profile.AddBrowserExtensionAsync(folder);
                    var loaded = new TaskCompletionSource<bool>();
                    core.NavigationCompleted += (_, e) => loaded.TrySetResult(e.IsSuccess);
                    core.Navigate($"chrome-extension://{extension.Id}/src/views/sidePanel/main.html");
                    if (!await loaded.Task.WaitAsync(TimeSpan.FromSeconds(30))) throw new Exception("Panel failed to load.");
                    BrowserPopupService.Panel = core;
                    using var game = new WebView2();
                    Controls.Add(game);
                    await game.EnsureCoreWebView2Async(environment);
                    await TarouCompatibilityService.RegisterAsync(game.CoreWebView2);
                    game.CoreWebView2.SetVirtualHostNameToFolderMapping("game.granbluefantasy.jp",
                        Path.Combine(AppContext.BaseDirectory, "fixtures"), CoreWebView2HostResourceAccessKind.DenyCors);
                    var reserve = new TcpListener(IPAddress.Loopback, 0);
                    reserve.Start();
                    var port = ((IPEndPoint)reserve.LocalEndpoint).Port;
                    reserve.Stop();
                    using var listener = new HttpListener();
                    listener.Prefixes.Add($"http://127.0.0.1:{port}/");
                    listener.Start();
                    game.CoreWebView2.Navigate($"https://game.granbluefantasy.jp/socket.html?port={port}");
                    var request = await listener.GetContextAsync().WaitAsync(TimeSpan.FromSeconds(20));
                    var socketContext = await request.AcceptWebSocketAsync(null);
                    using var socket = socketContext.WebSocket;
                    var packet = "42" + JsonSerializer.Serialize(new object[] { "raid", new {
                        mvpUpdate = new { mvpList = new[] { new { user_id = "grancypher-test", rank = 1, point = "123456789" } } }
                    } });
                    await socket.SendAsync(Encoding.UTF8.GetBytes(packet), WebSocketMessageType.Text, true, CancellationToken.None);
                    await Task.Delay(1500);
                    await core.ExecuteScriptAsync("""
                        (async () => {
                          const result = {};
                          try { result.debuggerTargets = await chrome.debugger.getTargets(); }
                          catch (error) { result.debuggerError = String(error); }
                          result.tabs = await chrome.tabs.query({});
                          try { result.contexts = await chrome.runtime.getContexts({}); }
                          catch (error) { result.contexts = String(error); }
                          const tab = result.tabs.find(tab => tab.id != null);
                          if (tab) {
                            try {
                              await chrome.debugger.attach({tabId:tab.id}, '1.3');
                              await chrome.debugger.sendCommand({tabId:tab.id}, 'Network.enable');
                              result.attach = 'ok';
                              await chrome.debugger.detach({tabId:tab.id});
                            } catch (error) { result.attach = String(error); }
                          }
                          await new Promise(resolve => setTimeout(resolve, 1500));
                          result.storage = await chrome.storage.local.get(null);
                          window.__probeResult = result;
                        })().catch(error => window.__probeResult = {error:String(error)});
                        """);
                    for (var i = 0; i < 100; i++)
                    {
                        var result = await core.ExecuteScriptAsync("window.__probeResult ?? null");
                        if (result == "null") { await Task.Delay(100); continue; }
                        using var json = JsonDocument.Parse(result);
                        var root = json.RootElement;
                        var bridge = BrowserPopupService.Response;
                        var success = bridge?.Contains("true") == true && result.Contains("123456789");
                        Console.WriteLine(JsonSerializer.Serialize(new {
                            Runtime = environment.BrowserVersionString,
                            DebuggerError = root.TryGetProperty("debuggerError", out var error) ? error.GetString() : null,
                            Targets = root.TryGetProperty("debuggerTargets", out var targets) ? targets.ToString() : null,
                            Tabs = root.TryGetProperty("tabs", out var tabs) ? tabs.ToString() : null,
                            Attach = root.TryGetProperty("attach", out var attach) ? attach.ToString() : null,
                            Contexts = root.TryGetProperty("contexts", out var contexts) ? contexts.ToString() : null,
                            BridgeResponse = bridge, ContributionPersisted = result.Contains("123456789"),
                            Success = success
                        }, new JsonSerializerOptions { WriteIndented = true }));
                        Environment.ExitCode = success ? 0 : 1;
                        return;
                    }
                    throw new TimeoutException("Bridge probe timed out.");
                }
                catch (Exception ex) { Console.WriteLine(ex); Environment.ExitCode = 1; }
                finally { Close(); }
            };
        }
    }
}

namespace GranblueBrowser.Services
{
    internal static class AppServices
    {
        public static void Log(string message) => Console.WriteLine(message);
    }
    internal static class BrowserPopupService
    {
        public static CoreWebView2? Panel;
        public static string? Response;
        public static async Task ForwardTarouWebSocketAsync(string payload)
        {
            var message = JsonSerializer.Serialize(new { type = TarouCompatibilityService.MessageType, payloadData = payload });
            await Panel!.ExecuteScriptAsync($"chrome.runtime.sendMessage({message}).then(result => window.__bridgeResponse = result);");
            for (var i = 0; i < 30; i++)
            {
                Response = await Panel.ExecuteScriptAsync("window.__bridgeResponse ?? null");
                if (Response != "null") return;
                await Task.Delay(100);
            }
        }
    }
}
