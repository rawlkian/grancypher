using GranblueBrowser.Models;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

public static class BrowserUserAgentService
{
    public static void AttachPopup(CoreWebView2NewWindowRequestedEventArgs request, CoreWebView2 popup, BrowserUserAgentMode mode)
    {
        request.NewWindow = popup;
        // The runtime replaces the target's initial WebContents during handoff.
        // Reapply before the caller completes its deferral, so the FIRST request
        // uses the selected identity, without reloading or breaking window.opener.
        Apply(popup, mode);
    }

    public static void Apply(CoreWebView2 webView, BrowserUserAgentMode mode)
    {
        // Called on a new view before navigation. Default leaves native identity
        // and Client Hints untouched; mode changes require an application restart.
        if (mode == BrowserUserAgentMode.Default || !Enum.IsDefined(mode)) return;
        var version = webView.Environment.BrowserVersionString.Split(' ')[0];
        webView.Settings.UserAgent = mode switch
        {
            BrowserUserAgentMode.AndroidChrome => $"Mozilla/5.0 (Linux; Android 10; K) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/{version} Mobile Safari/537.36",
            BrowserUserAgentMode.IosSafari => "Mozilla/5.0 (iPhone; CPU iPhone OS 17_5 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/17.5 Mobile/15E148 Safari/604.1",
            _ => throw new ArgumentOutOfRangeException(nameof(mode))
        };
    }
}
