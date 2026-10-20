using System.Runtime.CompilerServices;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

internal static class GameInputBoundaryService
{
    internal static bool IsEnabled => Environment.GetEnvironmentVariable("GRANCYPHER_DISABLE_MAP_INPUT_FIX") != "1";
    internal const string ResponseHeader = GbfResourceCachePolicy.TransientResponseHeader;
    private static readonly ConditionalWeakTable<CoreWebView2, Registration> Registrations = new();
    private static readonly Regex Module = new("""\bdefine\(\s*['"]util/touch['"]\s*,""", RegexOptions.CultureInvariant, TimeSpan.FromMilliseconds(200));
    private static readonly Regex Boundary = new("""\(\s*(?<element>[$a-zA-Z_][$\w]*)\.offset\(\)\.left\s*\+\s*\k<element>\.width\(\)\s*\)\s*\*\s*\k<element>\.css\(\s*['"]zoom['"]\s*\)""",
        RegexOptions.CultureInvariant, TimeSpan.FromMilliseconds(200));
    private const string Marker = "/*grancypher:displayed-input-boundary*/";

    internal static bool IsRegistered(CoreWebView2 core) => Registrations.TryGetValue(core, out _);

    internal static bool IsTargetResponse(CoreWebView2 core, string url) =>
        IsEnabled && IsRegistered(core) &&
        Uri.TryCreate(core.Source, UriKind.Absolute, out var page) && page.Host == "game.granbluefantasy.jp" &&
        GbfResourceCachePolicy.IsCacheableUrl(url) &&
        new Uri(url).AbsolutePath.EndsWith("/js/lib/locallib.js", StringComparison.Ordinal);

    internal static bool TryRewrite(string source, out string corrected)
    {
        corrected = source;
        var module = Module.Match(source);
        if (!module.Success) return false;
        var end = source.IndexOf("\ndefine(", module.Index + module.Length, StringComparison.Ordinal);
        if (end < 0) end = source.Length;
        var body = source[module.Index..end];
        if (body.Contains(Marker, StringComparison.Ordinal)) return false;
        var matches = Boundary.Matches(body);
        // Fail open when the game changes this module; never rewrite arbitrary
        // formulas elsewhere in the bundle or guess at a new implementation.
        if (matches.Count != 1) return false;
        var match = matches[0];
        var index = module.Index + match.Index;
        corrected = source[..index] + match.Groups["element"].Value +
            "[0].getBoundingClientRect().right" + Marker + source[(index + match.Length)..];
        return true;
    }

    internal static async Task RegisterAsync(CoreWebView2 core, Action<string>? log = null)
    {
        if (!IsEnabled || IsRegistered(core)) return;
        var registration = new Registration(core, log);
        Registrations.Add(core, registration);
        registration.Receiver.DevToolsProtocolEventReceived += registration.OnEvent;
        try
        {
            await core.CallDevToolsProtocolMethodAsync("Fetch.enable", """
                {"patterns":[{"urlPattern":"https://prd-game-a*-granbluefantasy.akamaized.net/*/js/lib/locallib.js*","requestStage":"Response"},
                {"urlPattern":"https://prd-game-a*-granbluefantasy-steam.akamaized.net/*/js/lib/locallib.js*","requestStage":"Response"}]}
                """);
        }
        catch
        {
            registration.Receiver.DevToolsProtocolEventReceived -= registration.OnEvent;
            Registrations.Remove(core);
            throw;
        }
    }

    internal static async Task UnregisterAsync(CoreWebView2 core)
    {
        if (!Registrations.TryGetValue(core, out var registration)) return;
        await core.CallDevToolsProtocolMethodAsync("Fetch.disable", "{}");
        registration.Receiver.DevToolsProtocolEventReceived -= registration.OnEvent;
        Registrations.Remove(core);
    }

    private sealed class Registration(CoreWebView2 core, Action<string>? log)
    {
        internal CoreWebView2DevToolsProtocolEventReceiver Receiver { get; } = core.GetDevToolsProtocolEventReceiver("Fetch.requestPaused");
        private static readonly HashSet<string> ReplacedHeaders = new(StringComparer.OrdinalIgnoreCase)
            { "Content-Length", "Content-Encoding", "Transfer-Encoding", "ETag", "Content-MD5", "Digest", "Content-Digest", "Cache-Control", "Expires", "Age", ResponseHeader };

        internal async void OnEvent(object? sender, CoreWebView2DevToolsProtocolEventReceivedEventArgs args)
        {
            string? requestId = null;
            var fulfilled = false;
            try
            {
                using var paused = JsonDocument.Parse(args.ParameterObjectAsJson);
                var response = paused.RootElement;
                requestId = response.GetProperty("requestId").GetString();
                var request = response.GetProperty("request");
                var url = request.GetProperty("url").GetString() ?? "";
                if (!Uri.TryCreate(core.Source, UriKind.Absolute, out var page) || page.Host != "game.granbluefantasy.jp" ||
                    request.GetProperty("method").GetString() != "GET" || !GbfResourceCachePolicy.IsCacheableUrl(url) ||
                    !new Uri(url).AbsolutePath.EndsWith("/js/lib/locallib.js", StringComparison.Ordinal) ||
                    !response.TryGetProperty("responseStatusCode", out var status) || status.GetInt32() != 200) return;
                using var content = JsonDocument.Parse(await core.CallDevToolsProtocolMethodAsync("Fetch.getResponseBody", JsonSerializer.Serialize(new { requestId })));
                var body = content.RootElement.GetProperty("body").GetString() ?? "";
                if (content.RootElement.TryGetProperty("base64Encoded", out var encoded) && encoded.GetBoolean())
                    body = Encoding.UTF8.GetString(Convert.FromBase64String(body));
                if (!TryRewrite(body, out var corrected)) return;
                var headers = new List<object>();
                foreach (var header in response.GetProperty("responseHeaders").EnumerateArray())
                {
                    var name = header.GetProperty("name").GetString() ?? "";
                    if (!ReplacedHeaders.Contains(name)) headers.Add(new { name, value = header.GetProperty("value").GetString() ?? "" });
                }
                // Do not persist a host-adjusted program under the CDN's original
                // validators or reuse its compiled disk cache on the next startup.
                headers.Add(new { name = "Cache-Control", value = "no-store" });
                headers.Add(new { name = ResponseHeader, value = "1" });
                await core.CallDevToolsProtocolMethodAsync("Fetch.fulfillRequest", JsonSerializer.Serialize(new
                {
                    requestId, responseCode = 200, responseHeaders = headers,
                    body = Convert.ToBase64String(Encoding.UTF8.GetBytes(corrected))
                }));
                fulfilled = true;
            }
            catch (Exception ex) { log?.Invoke($"Map input boundary response correction failed: {ex.GetType().Name}: {ex.Message}"); }
            finally
            {
                // Every unmatched/failed response must continue, including redirects,
                // network failures and future module revisions we do not recognize.
                if (!fulfilled && requestId is not null)
                {
                    try { await core.CallDevToolsProtocolMethodAsync("Fetch.continueRequest", JsonSerializer.Serialize(new { requestId })); }
                    catch (Exception ex) { log?.Invoke($"Map input boundary response continuation failed: {ex.GetType().Name}: {ex.Message}"); }
                }
            }
        }
    }
}
