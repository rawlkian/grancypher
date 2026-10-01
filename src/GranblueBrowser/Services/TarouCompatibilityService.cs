using System.Text.Json;
using System.Text.RegularExpressions;
using GranblueBrowser.Models;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

internal static class TarouCompatibilityService
{
    private const string Marker = "\n/* Grancypher WebSocket bridge v1 */";
    public const string MessageType = "grancypher:tarou:websocket";

    // Keep the same extension path/id so existing extension storage is retained.
    // The extra listener is inert in Chrome unless this application sends a message.
    public static void Prepare(BrowserExtensionEntry entry)
    {
        if (!entry.Name.Equals("Tarou", StringComparison.OrdinalIgnoreCase)) return;
        var path = Path.Combine(entry.FolderPath, "background.js");
        var source = File.ReadAllText(path);
        if (source.Contains(Marker, StringComparison.Ordinal)) return;
        var handler = Regex.Match(source,
            @"\.substring\(0,2\)===`42`&&(?<handler>[\w$]+)\(JSON\.parse\((?<payload>[\w$]+)\.substring\(2\)\)\[1\]\)");
        if (!handler.Success)
            throw new InvalidDataException("此版本太郎的 WebSocket 处理格式尚未兼容，未修改插件文件。");
        var bridge = BuildBridge(handler.Groups["handler"].Value);
        // Preserve a recoverable copy without changing Chrome's extension identity.
        var backup = path + ".grancypher-backup";
        if (!File.Exists(backup)) File.Copy(path, backup);
        var temporary = path + ".grancypher-" + Guid.NewGuid().ToString("N") + ".tmp";
        File.WriteAllText(temporary, source + Marker + "\n" + bridge);
        File.Move(temporary, path, overwrite: true);
        AppServices.Log("Tarou WebSocket compatibility listener installed; restart existing browser instances to reload it.");
    }

    internal static string BuildBridge(string handler) => $$"""
        chrome.runtime.onMessage.addListener((message, sender, reply) => {
          if (sender.id !== chrome.runtime.id || message?.type !== '{{MessageType}}') return;
          const payload = message.payloadData;
          if (typeof payload !== 'string' || !payload.startsWith('42')) return;
          try {
            const event = JSON.parse(payload.slice(2));
            if (!Array.isArray(event) || typeof event[1] !== 'object' || !event[1]) return;
            {{handler}}(event[1]);
            reply({ok:true});
          } catch (error) { reply({ok:false,error:String(error)}); }
        });
        """;

    public static async Task RegisterAsync(CoreWebView2 webView)
    {
        var receiver = webView.GetDevToolsProtocolEventReceiver("Network.webSocketFrameReceived");
        receiver.DevToolsProtocolEventReceived += async (_, args) =>
        {
            try
            {
                if (!Uri.TryCreate(webView.Source, UriKind.Absolute, out var source) ||
                    source.Host is not ("game.granbluefantasy.jp" or "gbf.game.mbga.jp")) return;
                using var document = JsonDocument.Parse(args.ParameterObjectAsJson);
                var response = document.RootElement.GetProperty("response");
                if (response.GetProperty("opcode").GetInt32() != 1) return;
                var payload = response.GetProperty("payloadData").GetString();
                if (payload is null || !payload.StartsWith("42", StringComparison.Ordinal)) return;
                using var packet = JsonDocument.Parse(payload[2..]);
                if (packet.RootElement.ValueKind != JsonValueKind.Array || packet.RootElement.GetArrayLength() < 2 ||
                    packet.RootElement[1].ValueKind != JsonValueKind.Object) return;
                var battleEvent = packet.RootElement[1];
                // Only forward contribution snapshots. Other events (chat etc.) may already
                // arrive through the extension debugger and must not be processed twice.
                JsonElement contribution;
                if (battleEvent.TryGetProperty("mvpUpdate", out contribution))
                    await BrowserPopupService.ForwardTarouWebSocketAsync(
                        "42" + JsonSerializer.Serialize(new object[] { "raid", new { mvpUpdate = contribution } }));
                else if (battleEvent.TryGetProperty("memberJoin", out contribution) &&
                    contribution.TryGetProperty("mvpList", out var members))
                    await BrowserPopupService.ForwardTarouWebSocketAsync(
                        "42" + JsonSerializer.Serialize(new object[] { "raid", new { mvpUpdate = new { mvpList = members } } }));
            }
            catch (Exception ex) { AppServices.Log($"Tarou WebSocket forwarding failed: {ex.Message}"); }
        };
        await webView.CallDevToolsProtocolMethodAsync("Network.enable", "{}");
    }
}
