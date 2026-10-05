using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;
using GranblueBrowser.Models;

namespace GranblueBrowser.Services;

internal static class TarouNotificationAudioPatch
{
    private const string Marker = "/* Grancypher Tarou notification audio v1 */";
    private const string MessageType = "grancypher:tarou:notification-audio";
    public static void Prepare(BrowserExtensionEntry entry)
    {
        if (string.IsNullOrWhiteSpace(entry.NotificationAudioToken)) entry.NotificationAudioToken = Convert.ToHexString(RandomNumberGenerator.GetBytes(24));
        var assets = Path.Combine(entry.FolderPath, "assets");
        if (!Directory.Exists(assets)) return;
        foreach (var path in Directory.EnumerateFiles(assets, "*.js"))
        {
            var source = File.ReadAllText(path);
            var updated = PatchSource(source, entry.NotificationAudioToken);
            if (updated == source) continue;
            if (!File.Exists(path + ".grancypher-backup")) File.Copy(path, path + ".grancypher-backup");
            var temporary = path + ".grancypher-" + Guid.NewGuid().ToString("N") + ".tmp";
            File.WriteAllText(temporary, updated);
            File.Move(temporary, path, true);
        }
    }

    internal static string PatchSource(string source, string token)
    {
        if (source.Contains(Marker, StringComparison.Ordinal))
            source = Regex.Replace(source, Regex.Escape(Marker) + @"if\(.*?return;\}", "", RegexOptions.Singleline);
        // Tarou explicitly plays its notification in an isolated script on the game tab.
        // Keep the original playback in Chrome, where our host marker is absent.
        return Regex.Replace(source,
            @"function (?<fn>[\w$]+)\((?<url>[\w$]+),(?<volume>[\w$]+)\)\{(?<body>(?:let|const|var) (?<audio>[\w$]+)=new Audio\(\k<url>\);\k<audio>\.volume=\k<volume>[,;]\k<audio>\.play\(\))\}",
            match => "function " + match.Groups["fn"].Value + "(" + match.Groups["url"].Value + "," + match.Groups["volume"].Value + "){" + Marker +
                "if((document.documentElement?.getAttribute('data-grancypher-tarou-audio')||'').split(',').includes(" + JsonSerializer.Serialize(token) + ")){" +
                "window.postMessage({type:" + JsonSerializer.Serialize(MessageType) + ",token:" + JsonSerializer.Serialize(token) +
                ",url:" + match.Groups["url"].Value + ",volume:" + match.Groups["volume"].Value + "},'*');return;}" + match.Groups["body"].Value + "}");
    }
}
