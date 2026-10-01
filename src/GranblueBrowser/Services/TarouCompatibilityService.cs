using System.Text.Json;
using System.Text.RegularExpressions;
using System.Runtime.CompilerServices;
using GranblueBrowser.Models;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

internal static class TarouCompatibilityService
{
    private const string Marker = "\n/* Grancypher WebSocket bridge v1 */";
    public const string MessageType = "grancypher:tarou:websocket";
    private static readonly ConditionalWeakTable<CoreWebView2, object> Registered = new();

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
        if (Registered.TryGetValue(webView, out _)) return;
        Registered.Add(webView, new object());
        webView.ContextMenuRequested += (_, args) => RemoveTarouWindowMenus(args.MenuItems);
        var receiver = webView.GetDevToolsProtocolEventReceiver("Network.webSocketFrameReceived");
        async void OnFrameReceived(object? sender, CoreWebView2DevToolsProtocolEventReceivedEventArgs args)
        {
            try
            {
                if (!Uri.TryCreate(webView.Source, UriKind.Absolute, out var source) ||
                    source.Host is not ("game.granbluefantasy.jp" or "gbf.game.mbga.jp")) return;
                using var document = JsonDocument.Parse(args.ParameterObjectAsJson);
                var response = document.RootElement.GetProperty("response");
                if (response.GetProperty("opcode").GetInt32() != 1) return;
                var payload = response.GetProperty("payloadData").GetString();
                var snapshot = ProjectBattleSnapshots(payload);
                if (snapshot is not null) await BrowserPopupService.ForwardTarouWebSocketAsync(snapshot);
            }
            catch (Exception ex) { AppServices.Log($"Tarou WebSocket forwarding failed: {ex.Message}"); }
        }
        receiver.DevToolsProtocolEventReceived += OnFrameReceived;
        try { await webView.CallDevToolsProtocolMethodAsync("Network.enable", "{}"); }
        catch
        {
            receiver.DevToolsProtocolEventReceived -= OnFrameReceived;
            Registered.Remove(webView);
            throw;
        }
    }

    internal static void RemoveTarouWindowMenus(IList<CoreWebView2ContextMenuItem> items)
    {
        // Filter the host menu only: do not modify the extension's Chrome behavior.
        for (var index = items.Count - 1; index >= 0; index--)
        {
            var item = items[index];
            if (item.Kind != CoreWebView2ContextMenuItemKind.Submenu) continue;
            if (item.Name == "extension" && item.Label.Equals("Tarou", StringComparison.OrdinalIgnoreCase))
            {
                for (var i = item.Children.Count - 1; i >= 0; i--)
                    if (item.Children[i].Label is "开启侧边栏" or "开启窗口栏") item.Children.RemoveAt(i);
                if (item.Children.Count == 0) items.RemoveAt(index);
            }
            else RemoveTarouWindowMenus(item.Children);
        }
    }

    internal static string? ProjectBattleSnapshots(string? payload)
    {
        if (payload is null || !payload.StartsWith("42", StringComparison.Ordinal)) return null;
        try
        {
            using var packet = JsonDocument.Parse(payload[2..]);
            if (packet.RootElement.ValueKind != JsonValueKind.Array || packet.RootElement.GetArrayLength() < 2 ||
                packet.RootElement[1].ValueKind != JsonValueKind.Object) return null;
            var battleEvent = packet.RootElement[1];
            var snapshots = new Dictionary<string, object>();
            // These overwrite current state and are safe even if Chrome's debugger also
            // delivers them. Never replay append-only chat or participant events here.
            foreach (var key in new[] { "bossUpdate", "uniqueGaugeUp" })
                if (battleEvent.TryGetProperty(key, out var value) && value.ValueKind == JsonValueKind.Object &&
                    value.TryGetProperty("param", out var parameters) && parameters.ValueKind == JsonValueKind.Object)
                    snapshots[key] = value;
            if (battleEvent.TryGetProperty("battleFinish", out var finish) &&
                finish.ValueKind is JsonValueKind.True or JsonValueKind.Object)
                snapshots["battleFinish"] = finish;
            if (battleEvent.TryGetProperty("mvpUpdate", out var contribution) &&
                contribution.ValueKind == JsonValueKind.Object &&
                contribution.TryGetProperty("mvpList", out var list) && list.ValueKind == JsonValueKind.Array)
                snapshots["mvpUpdate"] = contribution;
            else if (battleEvent.TryGetProperty("memberJoin", out var members) &&
                members.ValueKind == JsonValueKind.Object && members.TryGetProperty("mvpList", out list) &&
                list.ValueKind == JsonValueKind.Array)
                snapshots["mvpUpdate"] = new { mvpList = list };
            return snapshots.Count == 0 ? null : "42" + JsonSerializer.Serialize(
                new object[] { packet.RootElement[0], snapshots });
        }
        catch (JsonException) { return null; }
    }
}
