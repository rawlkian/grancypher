using System.Text.Json;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

internal static class BrowserLoginDiagnostics
{
    public static async Task RegisterAsync(CoreWebView2 webView)
    {
        webView.GetDevToolsProtocolEventReceiver("Network.responseReceived").DevToolsProtocolEventReceived += (_, args) =>
        {
            try
            {
                using var document = JsonDocument.Parse(args.ParameterObjectAsJson);
                var root = document.RootElement;
                var response = root.GetProperty("response");
                var status = response.GetProperty("status").GetDouble();
                if (status < 400 || !Uri.TryCreate(response.GetProperty("url").GetString(), UriKind.Absolute, out var uri)) return;
                var host = uri.IdnHost;
                if (!(host == "granbluefantasy.jp" || host.EndsWith(".granbluefantasy.jp", StringComparison.OrdinalIgnoreCase) ||
                      host == "mobage.jp" || host.EndsWith(".mobage.jp", StringComparison.OrdinalIgnoreCase) ||
                      host == "mbga.jp" || host.EndsWith(".mbga.jp", StringComparison.OrdinalIgnoreCase))) return;
                // Never record a path, query, response body, account or cookie value.
                AppServices.Log($"Login-related HTTP failure; host={host}; status={status}; type={root.GetProperty("type").GetString()}.");
            }
            catch (Exception ex) when (ex is JsonException or KeyNotFoundException or InvalidOperationException or UriFormatException) { }
        };
        webView.GetDevToolsProtocolEventReceiver("Network.loadingFailed").DevToolsProtocolEventReceived += (_, args) =>
        {
            try
            {
                using var document = JsonDocument.Parse(args.ParameterObjectAsJson);
                var root = document.RootElement;
                var type = root.TryGetProperty("type", out var resource) ? resource.GetString() : "unknown";
                var error = root.TryGetProperty("errorText", out var text) ? text.GetString() : "unknown";
                var canceled = root.TryGetProperty("canceled", out var cancel) && cancel.GetBoolean();
                if (canceled) AppServices.Debug($"Network loading failed; type={type}; error={error}; canceled=True.");
                else AppServices.Log($"Network loading failed; type={type}; error={error}; canceled=False.");
            }
            catch (JsonException) { }
        };
        webView.GetDevToolsProtocolEventReceiver("Audits.issueAdded").DevToolsProtocolEventReceived += (_, args) =>
        {
            try
            {
                using var document = JsonDocument.Parse(args.ParameterObjectAsJson);
                var issue = document.RootElement.GetProperty("issue");
                if (issue.GetProperty("code").GetString() == "CookieIssue")
                {
                    var details = issue.GetProperty("details").GetProperty("cookieIssueDetails");
                    if (details.TryGetProperty("cookieExclusionReasons", out var reasons) && reasons.GetArrayLength() > 0)
                        AppServices.Log($"Cookie excluded; operation={details.GetProperty("operation").GetString()}; reasons={string.Join(",", reasons.EnumerateArray().Select(reason => reason.GetString()))}.");
                    return;
                }
                if (issue.GetProperty("code").GetString() != "FederatedAuthRequestIssue") return;
                var reason = issue.GetProperty("details").GetProperty("federatedAuthRequestIssueDetails")
                    .GetProperty("federatedAuthRequestIssueReason").GetString();
                // Only the diagnostic reason, never account details, URLs or tokens.
                AppServices.Log($"Federated authentication issue: {reason}");
            }
            catch (Exception ex) when (ex is JsonException or KeyNotFoundException or InvalidOperationException) { }
        };
        try
        {
            await webView.CallDevToolsProtocolMethodAsync("Network.enable", "{}");
            await webView.CallDevToolsProtocolMethodAsync("Audits.enable", "{}");
        }
        catch (Exception ex) { AppServices.Log($"Authentication diagnostics unavailable: {ex.Message}"); }
    }
}
