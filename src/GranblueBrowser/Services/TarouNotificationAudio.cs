using System.Runtime.CompilerServices;
using System.Text.Json;
using System.Text.RegularExpressions;
using GranblueBrowser.Models;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

internal static class TarouNotificationAudio
{
    internal const string MessageType = "grancypher:tarou:notification-audio";
    private static readonly ConditionalWeakTable<CoreWebView2, Registration> Registrations = new();
    public static event Action<Uri, double>? PlayRequested;

    public static async Task RegisterAsync(CoreWebView2 view)
    {
        if (!Registrations.TryGetValue(view, out var registration))
        {
            registration = new Registration();
            Registrations.Add(view, registration);
            view.WebMessageReceived += (_, args) => Receive(args);
        }
        if (registration.ScriptId is not null) view.RemoveScriptToExecuteOnDocumentCreated(registration.ScriptId);
        var tokens = AppServices.Settings.Current.Extensions.Where(entry => entry.Enabled && ExtensionService.IsTarou(entry))
            .Select(entry => entry.NotificationAudioToken).Where(token => !string.IsNullOrWhiteSpace(token)).ToArray();
        var script = BuildRelay(tokens);
        registration.ScriptId = await view.AddScriptToExecuteOnDocumentCreatedAsync(script);
        await view.ExecuteScriptAsync(script);
    }

    internal static string BuildRelay(string[] tokens) => $$$"""
        (()=>{
          const type={{{JsonSerializer.Serialize(MessageType)}}};
          window.__grancypherTarouAudioTokens=new Set({{{JsonSerializer.Serialize(tokens)}}});
          const mark=()=>{if(document.documentElement)document.documentElement.setAttribute('data-grancypher-tarou-audio',[...window.__grancypherTarouAudioTokens].join(','));};
          mark();if(!document.documentElement){const observer=new MutationObserver(()=>{mark();if(document.documentElement)observer.disconnect();});observer.observe(document,{childList:true});}
          if(window.__grancypherTarouAudioRelay)return;
          window.__grancypherTarouAudioRelay=true;
          window.addEventListener('message',event=>{const data=event.data;
            if(event.source===window&&data?.type===type&&window.__grancypherTarouAudioTokens.has(data.token))window.chrome?.webview?.postMessage(data);
          });
        })();
        """;

    private static void Receive(CoreWebView2WebMessageReceivedEventArgs args)
    {
        try
        {
            if (!Uri.TryCreate(args.Source, UriKind.Absolute, out var page) ||
                page.Host is not ("game.granbluefantasy.jp" or "gbf.game.mbga.jp")) return;
            using var document = JsonDocument.Parse(args.WebMessageAsJson);
            var root = document.RootElement;
            if (!root.TryGetProperty("type", out var type) || type.GetString() != MessageType) return;
            var token = root.GetProperty("token").GetString();
            if (!AppServices.Settings.Current.Extensions.Any(entry => entry.Enabled && ExtensionService.IsTarou(entry) && entry.NotificationAudioToken == token)) return;
            if (TryReadSound(root, out var url, out var volume)) PlayRequested?.Invoke(url!, volume);
        }
        catch (Exception ex) when (ex is JsonException or KeyNotFoundException or InvalidOperationException or ArgumentException) { }
    }

    internal static bool TryReadSound(JsonElement message, out Uri? url, out double volume)
    {
        volume = 0;
        if (!Uri.TryCreate(message.GetProperty("url").GetString(), UriKind.Absolute, out url) || url.Scheme != "https" ||
            !Regex.IsMatch(url.IdnHost, @"^prd-game-a\d{0,2}-granbluefantasy\.akamaized\.net$") ||
            !url.AbsolutePath.StartsWith("/assets/sound/se/", StringComparison.Ordinal) ||
            !url.AbsolutePath.EndsWith(".mp3", StringComparison.OrdinalIgnoreCase) || url.Query.Length > 0 || url.Fragment.Length > 0 ||
            url.UserInfo.Length > 0 || !url.IsDefaultPort || !message.GetProperty("volume").TryGetDouble(out volume) || !double.IsFinite(volume)) return false;
        volume = Math.Clamp(volume, 0, 1);
        return true;
    }

    private sealed class Registration { public string? ScriptId; }
}
