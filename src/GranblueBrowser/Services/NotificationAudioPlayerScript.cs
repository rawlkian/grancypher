using System.Text.Json;

namespace GranblueBrowser.Services;

internal static class NotificationAudioPlayerScript
{
    internal static string Create(Uri url, double volume) => $$"""
        (()=>{const sounds=globalThis.__tarouNotificationSounds??=new Set();
          const audio=new Audio({{JsonSerializer.Serialize(url.AbsoluteUri)}});audio.volume={{JsonSerializer.Serialize(volume)}};
          sounds.add(audio);audio.onended=audio.onerror=()=>sounds.delete(audio);audio.play().catch(()=>sounds.delete(audio));
        })();
        """;
}
