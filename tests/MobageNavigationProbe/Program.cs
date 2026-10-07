using System.Text;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

internal static class Program
{
    private const string Http = "http://www.mbga.jp/_connect_session_gateway";
    private const string Https = "https://www.mbga.jp/_connect_session_gateway";
    private const string Query = "?id_token=synthetic%2Btoken%2Fvalue%3D&next=%2Fcoin%3Fa%3D1";

    [STAThread]
    private static int Main()
    {
        Check(MobageNavigationService.GetSecureNavigationUrl(Http + Query + "#fragment") == Https + Query + "#fragment",
            "Signed query encoding and fragment are preserved");
        foreach (var path in new[] { "_coin_buy", "_connect_login", "_lg", "other" })
            Check(MobageNavigationService.GetSecureNavigationUrl("http://www.mbga.jp/" + path + Query) ==
                "https://www.mbga.jp/" + path + Query, "Later payment/login pages are upgraded");
        foreach (var url in new[] { Https + Query,
            "http://www.mbga.jp.evil.test/_connect_session_gateway", "http://www.mbga.jp:8080/_connect_session_gateway",
            "http://evil.test/?next=" + Http, "http://user@www.mbga.jp/_connect_session_gateway" })
            Check(MobageNavigationService.GetSecureNavigationUrl(url) is null, "Unrelated URL remains unchanged");

        ApplicationConfiguration.Initialize();
        var exitCode = 1;
        using var form = new Form { Width = 650, Height = 450, Text = "Isolated Mobage navigation probe" };
        using var view = new WebView2 { Dock = DockStyle.Fill };
        using var popupForm = new Form { Width = 400, Height = 300 };
        using var popup = new WebView2 { Dock = DockStyle.Fill };
        form.Controls.Add(view);
        popupForm.Controls.Add(popup);
        form.Shown += async (_, _) =>
        {
            try
            {
                var environment = await CoreWebView2Environment.CreateAsync(userDataFolder:
                    Path.Combine(Path.GetTempPath(), "Grancypher-MobageProbe-" + Guid.NewGuid().ToString("N")));
                await view.EnsureCoreWebView2Async(environment);
                popupForm.Show(form);
                await popup.EnsureCoreWebView2Async(environment);
                var core = view.CoreWebView2;
                var target = popup.CoreWebView2;
                MobageNavigationService.Register(core);
                MobageNavigationService.Register(target);
                var requests = new List<(string Url, string Method, string Body, string Cookie, string Ua)>();
                foreach (var browser in new[] { core, target })
                {
                    // All fixture traffic is answered locally; never contact Mobage.
                    browser.AddWebResourceRequestedFilter("*", CoreWebView2WebResourceContext.All,
                        CoreWebView2WebResourceRequestSourceKinds.All);
                    browser.WebResourceRequested += (_, args) =>
                    {
                        if (args.Response is not null) return; // Production HTTP redirect.
                        var request = args.Request;
                        var body = request.Content is null ? "" : new StreamReader(request.Content, leaveOpen: true).ReadToEnd();
                        if (request.Content?.CanSeek == true) request.Content.Position = 0;
                        requests.Add((request.Uri, request.Method, body,
                            request.Headers.Contains("Cookie") ? request.Headers.GetHeader("Cookie") : "",
                            request.Headers.Contains("User-Agent") ? request.Headers.GetHeader("User-Agent") : ""));
                        if (request.Uri == Https + "?chain=1")
                        {
                            args.Response = environment.CreateWebResourceResponse(null, 302, "Found",
                                "Location: http://www.mbga.jp/_coin_buy\r\nCache-Control: no-store\r\n");
                            return;
                        }
                        args.Response = environment.CreateWebResourceResponse(
                            new MemoryStream(Encoding.UTF8.GetBytes("<!doctype html><title>Local payment fixture</title>")),
                            200, "OK", "Content-Type: text/html\r\nCache-Control: no-store\r\n");
                    };
                }
                core.CookieManager.AddOrUpdateCookie(core.CookieManager.CreateCookie(
                    "payment-probe", "synthetic-session", ".mbga.jp", "/"));
                await Navigate(core, () => core.Navigate("https://game-probe.test/"));
                core.NewWindowRequested += (_, request) =>
                    BrowserUserAgentService.AttachPopup(request, target, BrowserUserAgentMode.AndroidChrome);
                await Navigate(target, () => _ = core.ExecuteScriptAsync(
                    $"window.open('{Http + Query}', 'payment')"));
                Check(target.Source == Https + Query, "First popup navigation lands on HTTPS");
                Check(requests.Any(r => r.Url == Https + Query && r.Method == "GET"), "Original encoded query reaches secure request");
                Check(!requests.Any(r => r.Url.StartsWith("http://www.mbga.jp/", StringComparison.Ordinal)), "Legacy HTTP request never reaches network fixture");
                Check(await target.ExecuteScriptAsync("window.opener !== null") == "true", "Popup retains opener");
                Check(requests.Last(r => r.Url == Https + Query).Cookie.Contains("payment-probe=synthetic-session"),
                    "Secure popup retains shared session cookie");
                Check(requests.Last(r => r.Url == Https + Query).Ua.Contains("Android"), "Popup retains selected user agent");
                await Navigate(target, () => target.Navigate(Http + "?id_token=synthetic-second"));
                Check(target.Source == Https + "?id_token=synthetic-second", "Subsequent popup navigation is upgraded");
                await Navigate(target, () => target.Navigate(Http + "?chain=1"));
                Check(target.Source == "https://www.mbga.jp/_coin_buy", "Gateway server redirect to HTTP coin purchase lands on HTTPS");
                Check(await target.ExecuteScriptAsync("window.opener !== null") == "true", "Payment redirect chain retains opener");
                await Navigate(target, () => _ = target.ExecuteScriptAsync("location.href = 'http://www.mbga.jp/_connect_login'"));
                Check(target.Source == "https://www.mbga.jp/_connect_login", "Scripted later login navigation is upgraded");
                var post = environment.CreateWebResourceRequest("http://www.mbga.jp/_coin_buy" + Query, "POST",
                    new MemoryStream(Encoding.UTF8.GetBytes("probe=synthetic%2Bbody")),
                    "Content-Type: application/x-www-form-urlencoded");
                await Navigate(target, () => target.NavigateWithWebResourceRequest(post));
                Check(requests.Last(r => r.Url == "https://www.mbga.jp/_coin_buy" + Query) is { Method: "POST", Body: "probe=synthetic%2Bbody" },
                    "307 preserves POST method and encoded body");
                Check(!requests.Any(r => r.Url.StartsWith("http://www.mbga.jp/", StringComparison.Ordinal)),
                    "No payment or login step sends legacy HTTP traffic");
                await Navigate(core, () => core.Navigate(Http + Query));
                Check(core.Source == Https + Query, "Main pane uses same secure gateway policy");
                exitCode = 0;
            }
            catch (Exception ex) { Console.Error.WriteLine(ex); }
            finally { popupForm.Close(); form.Close(); }
        };
        Application.Run(form);
        return exitCode;
    }

    private static async Task Navigate(CoreWebView2 core, Action start)
    {
        var completion = new TaskCompletionSource<bool>();
        void Complete(object? sender, CoreWebView2NavigationCompletedEventArgs args) => completion.TrySetResult(args.IsSuccess);
        core.NavigationCompleted += Complete;
        try
        {
            start();
            Check(await completion.Task.WaitAsync(TimeSpan.FromSeconds(20)), "Fixture navigation completes");
        }
        finally { core.NavigationCompleted -= Complete; }
    }

    private static void Check(bool condition, string message)
    {
        if (!condition) throw new Exception(message);
        Console.WriteLine("PASS: " + message);
    }
}
