using System.Text.Json;
using System.Diagnostics;
using GranblueBrowser.Services;
using GranblueBrowser.Models;
using Microsoft.Web.WebView2.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

internal static class Program
{
    [STAThread]
    private static void Main()
    {
        WinRT.ComWrappersSupport.InitializeComWrappers();
        Application.Start(parameters =>
        {
            SynchronizationContext.SetSynchronizationContext(new Microsoft.UI.Dispatching.DispatcherQueueSynchronizationContext(
                Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread()));
            _ = new ProbeApplication();
        });
    }
}

internal sealed class ProbeApplication : Application
{
    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        var enabled = Environment.GetCommandLineArgs().Contains("--enabled");
        var arguments = Environment.GetCommandLineArgs();
        var graphicsIndex = Array.IndexOf(arguments, "--graphics");
        var graphics = graphicsIndex < 0 ? BrowserGraphicsBackend.Default
            : arguments.ElementAtOrDefault(graphicsIndex + 1) switch
            {
                "default" => BrowserGraphicsBackend.Default,
                "d3d11" => BrowserGraphicsBackend.Direct3D11,
                "gl" => BrowserGraphicsBackend.OpenGL,
                _ => throw new ArgumentException("Expected --graphics default, d3d11 or gl")
            };
        var root = Path.Combine(Path.GetTempPath(), "Grancypher-SilentDebuggerProbe-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        var page = new WebView2();
        var extensionPage = new WebView2();
        var grid = new Grid();
        grid.Children.Add(page);
        grid.Children.Add(extensionPage);
        var form = new Window { Title = "Isolated extension debugging probe", Content = grid };
        page.Loaded += async (_, _) =>
        {
            try
            {
                var settings = new SettingsService(root);
                await settings.LoadAsync();
                if (!settings.Current.SilentDebuggerExtensionApiEnabled) throw new Exception("Expected default on");
                settings.Current.SilentDebuggerExtensionApiEnabled = enabled;
                settings.Current.GraphicsBackend = graphics;
                await settings.SaveAsync();
                var restored = new SettingsService(root);
                await restored.LoadAsync();
                if (restored.Current.SilentDebuggerExtensionApiEnabled != enabled) throw new Exception("Setting not restored");
                if (restored.Current.GraphicsBackend != graphics) throw new Exception("Graphics setting not restored");
                // The experiment must also work when the general extensions switch is off (Tarou).
                if (restored.Current.ChromeExtensionsEnabled) throw new Exception("General extension support unexpectedly enabled");
                var environment = await new BrowserEnvironmentService(Path.Combine(root, "profile"), Path.Combine(root, "cache"), restored).GetAsync();
                await page.EnsureCoreWebView2Async(environment);
                await extensionPage.EnsureCoreWebView2Async(environment);
                async Task Navigate(CoreWebView2 core, string url)
                {
                    var loaded = new TaskCompletionSource<bool>();
                    void Complete(object? sender, CoreWebView2NavigationCompletedEventArgs e) => loaded.TrySetResult(e.IsSuccess);
                    core.NavigationCompleted += Complete;
                    try
                    {
                        core.Navigate(url);
                        if (!await loaded.Task.WaitAsync(TimeSpan.FromSeconds(20))) throw new Exception("Navigation failed: " + url);
                    }
                    finally { core.NavigationCompleted -= Complete; }
                }
                // WebView2 does not expose chrome://version. Read only this isolated browser process.
                var start = new ProcessStartInfo("powershell.exe")
                {
                    UseShellExecute = false, CreateNoWindow = true,
                    RedirectStandardOutput = true, RedirectStandardError = true
                };
                start.ArgumentList.Add("-NoProfile");
                start.ArgumentList.Add("-Command");
                start.ArgumentList.Add($"(Get-CimInstance Win32_Process -Filter 'ProcessId = {page.CoreWebView2.BrowserProcessId}').CommandLine");
                using var process = Process.Start(start)!;
                var commandLine = await process.StandardOutput.ReadToEndAsync();
                var processError = await process.StandardError.ReadToEndAsync();
                await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(20));
                if (process.ExitCode != 0) throw new Exception(processError);
                if (commandLine.Contains("--silent-debugger-extension-api") != enabled || !commandLine.Contains("--disk-cache-dir"))
                    throw new Exception("Unexpected actual browser arguments: " + commandLine);
                Console.WriteLine($"PASS: saved setting and real browser switch (enabled={enabled}); runtime={environment.BrowserVersionString}");
                var expectedAngle = graphics switch
                {
                    BrowserGraphicsBackend.Direct3D11 => "--use-angle=d3d11",
                    BrowserGraphicsBackend.OpenGL => "--use-angle=gl",
                    _ => ""
                };
                if (expectedAngle.Length == 0 ? commandLine.Contains("--use-angle") : !commandLine.Contains(expectedAngle))
                    throw new Exception("Unexpected graphics argument: " + commandLine);
                Console.WriteLine($"PASS: production environment uses saved graphics choice ({graphics}), preserves cache/debugger arguments.");
                if (arguments.Contains("--graphics-only"))
                {
                    await Navigate(page.CoreWebView2, "about:blank");
                    Console.WriteLine("Actual isolated WebGL renderer: " + await page.CoreWebView2.ExecuteScriptAsync("""
                        (()=>{const gl=document.createElement('canvas').getContext('webgl');
                          if(!gl)return 'WebGL unavailable';const ext=gl.getExtension('WEBGL_debug_renderer_info');
                          return ext?gl.getParameter(ext.UNMASKED_RENDERER_WEBGL):gl.getParameter(gl.RENDERER);})()
                        """));
                    return;
                }
                var folder = Path.Combine(root, "extension");
                Directory.CreateDirectory(folder);
                File.WriteAllText(Path.Combine(folder, "manifest.json"), """
                    {"manifest_version":3,"name":"Isolated debugger probe","version":"1.0","permissions":["debugger","tabs"],"action":{"default_popup":"probe.html"}}
                    """);
                File.WriteAllText(Path.Combine(folder, "probe.html"), "<!doctype html><title>Debugger probe</title>");
                var extension = await page.CoreWebView2.Profile.AddBrowserExtensionAsync(folder);
                await Navigate(page.CoreWebView2, "about:blank");
                await Navigate(extensionPage.CoreWebView2, $"chrome-extension://{extension.Id}/probe.html");
                await extensionPage.CoreWebView2.ExecuteScriptAsync("""
                    (async()=>{
                      let target;
                      try {
                        const targets=await chrome.debugger.getTargets();
                        const tab=targets.find(t=>t.url==='about:blank' && t.type==='page');
                        if(!tab) throw new Error('No isolated page target');
                        target={targetId:tab.id};
                        await chrome.debugger.attach(target,'1.3');
                        const result=await chrome.debugger.sendCommand(target,'Runtime.evaluate',{expression:'6*7',returnByValue:true});
                        await chrome.debugger.detach(target); target=null;
                        window.probeResult={value:result.result.value};
                      } catch(e) { window.probeResult={error:String(e)}; }
                      finally { if(target) try {await chrome.debugger.detach(target);}catch{} }
                    })();
                    """);
                string result = "null";
                for (var i = 0; i < 100 && result == "null"; i++)
                {
                    await Task.Delay(100);
                    result = await extensionPage.CoreWebView2.ExecuteScriptAsync("window.probeResult ?? null");
                }
                using var json = JsonDocument.Parse(result);
                if (!json.RootElement.TryGetProperty("value", out var value) || value.GetInt32() != 42)
                    throw new Exception("Debugger attach/evaluate/detach failed: " + result);
                Console.WriteLine("PASS: native extension debugger attach, command and detach on isolated page");
            }
            catch (Exception ex) { Console.Error.WriteLine(ex); Environment.ExitCode = 1; }
            finally { page.Close(); extensionPage.Close(); form.Close(); Exit(); }
        };
        form.Activate();
    }
}

namespace GranblueBrowser.Services
{
    public static class AppServices
    {
        public static void Log(string message) => Console.WriteLine(message);
    }
    public static class ShortcutService
    {
        public static string Normalize(string gesture) => gesture;
    }
}
