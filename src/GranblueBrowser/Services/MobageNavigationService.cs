using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

internal static class MobageNavigationService
{
    private const string LegacyOrigin = "http://www.mbga.jp/";

    public static string? GetSecureNavigationUrl(string url)
    {
        // Mobage can return legacy HTTP links at any step of its login/payment
        // flow (gateway, coin purchase, login callback, etc.). Upgrade document
        // navigation across this exact official origin, preserving signed URLs
        // verbatim. Other hosts, credentials and explicit ports do not match.
        if (!url.StartsWith(LegacyOrigin, StringComparison.OrdinalIgnoreCase)) return null;
        return "https" + url[4..];
    }

    public static void Register(CoreWebView2 webView)
    {
        webView.AddWebResourceRequestedFilter(LegacyOrigin + "*", CoreWebView2WebResourceContext.Document,
            CoreWebView2WebResourceRequestSourceKinds.All);
        webView.WebResourceRequested += (_, args) =>
        {
            if (args.ResourceContext != CoreWebView2WebResourceContext.Document ||
                GetSecureNavigationUrl(args.Request.Uri) is not { } secureUrl) return;
            // Redirect in Chromium instead of canceling and issuing a new GET:
            // retain the popup/opener, and preserve POST bodies when present.
            args.Response = webView.Environment.CreateWebResourceResponse(null, 307, "Temporary Redirect",
                "Location: " + secureUrl + "\r\nCache-Control: no-store\r\n");
        };
    }
}
