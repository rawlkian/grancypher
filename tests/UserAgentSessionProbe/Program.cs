using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using System.Collections.Concurrent;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;
using GranblueBrowser.Models;
using GranblueBrowser.Services;

internal static class Program
{
    private const string MobileUa = "Mozilla/5.0 (iPhone; CPU iPhone OS 17_5 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/17.5 Mobile/15E148 Safari/604.1";

    [STAThread]
    private static int Main(string[] args)
    {
        ApplicationConfiguration.Initialize();
        var result = 1;
        using var form = new Form { Width = 650, Height = 550, Text = "Isolated UA/session probe" };
        using var view = new WebView2 { Dock = DockStyle.Fill };
        using var extensionView = new WebView2 { Width = 1, Height = 1 };
        form.Controls.Add(view);
        form.Controls.Add(extensionView);
        form.Shown += async (_, _) =>
        {
            using var listener = new HttpListener();
            try
            {
                var reservation = new TcpListener(IPAddress.Loopback, 0);
                reservation.Start();
                var port = ((IPEndPoint)reservation.LocalEndpoint).Port;
                reservation.Stop();
                var origin = $"http://127.0.0.1:{port}/";
                listener.Prefixes.Add(origin);
                listener.Start();
                var documentUas = new ConcurrentDictionary<string, string>();
                var serving = Task.Run(async () =>
                {
                    while (listener.IsListening)
                    {
                        HttpListenerContext context;
                        try { context = await listener.GetContextAsync(); }
                        catch (Exception ex) when (ex is HttpListenerException or ObjectDisposedException) { break; }
                        var path = context.Request.Url!.AbsolutePath;
                        var ua = context.Request.UserAgent ?? "";
                        var cookie = context.Request.Cookies["probe-session"]?.Value == "local-test-only";
                        if (path == "/popup-redirect")
                        {
                            documentUas[path] = ua;
                            context.Response.StatusCode = 302;
                            context.Response.RedirectLocation = "/popup-final";
                            context.Response.Close();
                            continue;
                        }
                        string body;
                        if (path == "/echo")
                        {
                            context.Response.ContentType = "application/json";
                            body = JsonSerializer.Serialize(new { userAgent = ua, cookiePresent = cookie });
                        }
                        else
                        {
                            documentUas[path] = ua;
                            context.Response.Headers.Add("Set-Cookie", "probe-session=local-test-only; Path=/; HttpOnly; SameSite=Lax; Max-Age=3600");
                            context.Response.ContentType = "text/html";
                            body = "<!doctype html><title>Local session fixture</title><p>Local session fixture</p>";
                        }
                        context.Response.Headers.Add("Cache-Control", "no-store");
                        var bytes = Encoding.UTF8.GetBytes(body);
                        await context.Response.OutputStream.WriteAsync(bytes);
                        context.Response.Close();
                    }
                });
                var root = Path.Combine(Path.GetTempPath(), "Grancypher-UaSession-" + Guid.NewGuid().ToString("N"));
                var environment = await CoreWebView2Environment.CreateAsync(userDataFolder: Path.Combine(root, "profile"),
                    options: new CoreWebView2EnvironmentOptions { AreBrowserExtensionsEnabled = true });
                await view.EnsureCoreWebView2Async(environment);
                await extensionView.EnsureCoreWebView2Async(environment);
                var core = view.CoreWebView2;
                Console.WriteLine("Runtime: " + environment.BrowserVersionString);
                if (args.Length > 0)
                {
                    var source = Path.GetFullPath(args[0]);
                    var copy = Path.Combine(root, "extension");
                    foreach (var file in Directory.EnumerateFiles(source, "*", SearchOption.AllDirectories))
                    {
                        var target = Path.Combine(copy, Path.GetRelativePath(source, file));
                        Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                        File.Copy(file, target);
                    }
                    var extension = await core.Profile.AddBrowserExtensionAsync(copy);
                    using var manifest = JsonDocument.Parse(File.ReadAllText(Path.Combine(copy, "manifest.json")));
                    var popup = manifest.RootElement.GetProperty("action").GetProperty("default_popup").GetString();
                    var extCore = extensionView.CoreWebView2;
                    await Navigate(extCore, $"chrome-extension://{extension.Id}/{popup}");
                    // These keys belong only to the explicitly supplied real extension in this isolated profile.
                    await extCore.ExecuteScriptAsync($"chrome.storage.local.set({{uav:{JsonSerializer.Serialize(MobileUa)},uapl:'apple',uaps:'on',uars:JSON.stringify({{flag:false}})}})");
                    await Task.Delay(1500);
                    await Navigate(core, origin + "extension-first");
                    await Task.Delay(350);
                    await Navigate(core, origin + "extension-repeat");
                    await Task.Delay(350);
                    using var echo = JsonDocument.Parse(await FetchEcho(core));
                    Check(documentUas["/extension-repeat"] == MobileUa, "Real extension changes document request to iOS Safari");
                    Check(echo.RootElement.GetProperty("userAgent").GetString() != MobileUa, "Real extension leaves fetch request UA unchanged (mismatch reproduced)");
                    Check(echo.RootElement.GetProperty("cookiePresent").GetBoolean(), "Session cookie still sent after repeated navigation with real extension");
                    Console.WriteLine("Page navigator matches iOS: " + await core.ExecuteScriptAsync($"navigator.userAgent==={JsonSerializer.Serialize(MobileUa)}"));
                    await extension.EnableAsync(false);
                }
                BrowserUserAgentService.Apply(core, BrowserUserAgentMode.IosSafari);
                await Navigate(core, origin + "native-first");
                await Navigate(core, origin + "native-repeat");
                using var nativeEcho = JsonDocument.Parse(await FetchEcho(core));
                Check(documentUas["/native-repeat"] == MobileUa, "Native override changes document request UA");
                Check(nativeEcho.RootElement.GetProperty("userAgent").GetString() == MobileUa, "Native override also changes fetch request UA");
                Check(await core.ExecuteScriptAsync($"navigator.userAgent==={JsonSerializer.Serialize(MobileUa)}") == "true", "Native navigator UA matches requests");
                Check(nativeEcho.RootElement.GetProperty("cookiePresent").GetBoolean(), "Native override preserves session after navigation");
                using var popupForm = new Form { Width = 400, Height = 300 };
                using var popupView = new WebView2 { Dock = DockStyle.Fill };
                popupForm.Controls.Add(popupView);
                popupForm.Show(form);
                var popupLoaded = new TaskCompletionSource<bool>();
                core.NewWindowRequested += async (_, request) =>
                {
                    var deferral = request.GetDeferral();
                    try
                    {
                        await popupView.EnsureCoreWebView2Async(environment);
                        BrowserUserAgentService.Apply(popupView.CoreWebView2, BrowserUserAgentMode.IosSafari);
                        popupView.CoreWebView2.NavigationCompleted += (_, completed) => popupLoaded.TrySetResult(completed.IsSuccess);
                        BrowserUserAgentService.AttachPopup(request, popupView.CoreWebView2, BrowserUserAgentMode.IosSafari);
                    }
                    catch (Exception ex) { popupLoaded.TrySetException(ex); }
                    finally { deferral.Complete(); }
                };
                await core.ExecuteScriptAsync("window.open('/popup','login-popup')");
                Check(await popupLoaded.Task.WaitAsync(TimeSpan.FromSeconds(20)), "Actual window.open handoff completes");
                Check(documentUas["/popup"] == MobileUa, "First window.open document request uses selected UA");
                Check(await popupView.CoreWebView2.ExecuteScriptAsync($"navigator.userAgent==={JsonSerializer.Serialize(MobileUa)}") == "true", "First window.open document navigator uses selected UA");
                using var popupEcho = JsonDocument.Parse(await FetchEcho(popupView.CoreWebView2));
                Check(popupEcho.RootElement.GetProperty("userAgent").GetString() == MobileUa && popupEcho.RootElement.GetProperty("cookiePresent").GetBoolean(), "Same-profile popup sends matching UA and existing session");
                Check(await popupView.CoreWebView2.ExecuteScriptAsync("window.opener !== null") == "true", "Popup retains window.opener after UA handoff");
                await Navigate(popupView.CoreWebView2, origin + "popup-redirect");
                Check(documentUas["/popup-redirect"] == MobileUa && documentUas["/popup-final"] == MobileUa, "Popup preserves UA through server redirect");
                await Navigate(popupView.CoreWebView2, origin + "popup-next");
                using var nextEcho = JsonDocument.Parse(await FetchEcho(popupView.CoreWebView2));
                Check(documentUas["/popup-next"] == MobileUa && nextEcho.RootElement.GetProperty("cookiePresent").GetBoolean(), "Popup next navigation preserves UA and cookies");
                BrowserUserAgentService.Apply(core, BrowserUserAgentMode.AndroidChrome);
                await Navigate(core, origin + "android");
                using var androidEcho = JsonDocument.Parse(await FetchEcho(core));
                Check(documentUas["/android"].Contains("Android") && documentUas["/android"] == androidEcho.RootElement.GetProperty("userAgent").GetString(), "Production Android UA matches document and fetch requests");
                using var defaultView = new WebView2 { Width = 1, Height = 1 };
                form.Controls.Add(defaultView);
                await defaultView.EnsureCoreWebView2Async(environment);
                BrowserUserAgentService.Apply(defaultView.CoreWebView2, BrowserUserAgentMode.Default);
                await Navigate(defaultView.CoreWebView2, origin + "default");
                using var defaultEcho = JsonDocument.Parse(await FetchEcho(defaultView.CoreWebView2));
                Check(!documentUas["/default"].Contains("iPhone") && !documentUas["/default"].Contains("Android") && defaultEcho.RootElement.GetProperty("cookiePresent").GetBoolean(), "Returning to default restores desktop UA and preserves cookies");
                result = 0;
                listener.Stop();
                await serving;
            }
            catch (Exception ex) { Console.Error.WriteLine(ex); }
            finally { listener.Stop(); form.Close(); }
        };
        Application.Run(form);
        return result;
    }

    private static async Task<string> FetchEcho(CoreWebView2 core)
    {
        using var response = JsonDocument.Parse(await core.CallDevToolsProtocolMethodAsync("Runtime.evaluate",
            "{\"expression\":\"fetch('/echo').then(r=>r.json())\",\"awaitPromise\":true,\"returnByValue\":true}"));
        return response.RootElement.GetProperty("result").GetProperty("value").GetRawText();
    }

    private static async Task Navigate(CoreWebView2 core, string url)
    {
        var completion = new TaskCompletionSource<bool>();
        void Complete(object? sender, CoreWebView2NavigationCompletedEventArgs e) => completion.TrySetResult(e.IsSuccess);
        core.NavigationCompleted += Complete;
        try
        {
            core.Navigate(url);
            if (!await completion.Task.WaitAsync(TimeSpan.FromSeconds(20))) throw new Exception("Fixture navigation failed");
        }
        finally { core.NavigationCompleted -= Complete; }
    }

    private static void Check(bool condition, string message)
    {
        if (!condition) throw new Exception(message);
        Console.WriteLine("PASS: " + message);
    }
}
