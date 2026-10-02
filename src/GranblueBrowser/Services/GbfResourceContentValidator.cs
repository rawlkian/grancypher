using System.Text;

namespace GranblueBrowser.Services;

internal static class GbfResourceContentValidator
{
    public static bool IsValid(string address, string contentType, ReadOnlySpan<byte> prefix, long length)
    {
        if (length <= 0 || prefix.IsEmpty) return false;
        if (contentType.StartsWith("text/html", StringComparison.OrdinalIgnoreCase) ||
            contentType.StartsWith("application/xhtml", StringComparison.OrdinalIgnoreCase)) return false;

        if (!Uri.TryCreate(address, UriKind.Absolute, out var uri)) return false;
        var extension = Path.GetExtension(uri.AbsolutePath).ToLowerInvariant();
        if (LooksLikeHtml(prefix)) return false;
        return extension switch
        {
            ".png" => StartsWith(prefix, [0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]),
            ".jpg" or ".jpeg" => StartsWith(prefix, [0xFF, 0xD8, 0xFF]),
            ".gif" => StartsWithAscii(prefix, "GIF87a") || StartsWithAscii(prefix, "GIF89a"),
            ".webp" => prefix.Length >= 12 && StartsWithAscii(prefix, "RIFF") &&
                       Encoding.ASCII.GetString(prefix[8..12]) == "WEBP",
            ".woff" => StartsWithAscii(prefix, "wOFF"),
            ".woff2" => StartsWithAscii(prefix, "wOF2"),
            ".ttf" => StartsWith(prefix, [0x00, 0x01, 0x00, 0x00]),
            ".otf" => StartsWithAscii(prefix, "OTTO"),
            ".ogg" => StartsWithAscii(prefix, "OggS"),
            ".wav" => prefix.Length >= 12 && StartsWithAscii(prefix, "RIFF") &&
                      Encoding.ASCII.GetString(prefix[8..12]) == "WAVE",
            ".webm" => StartsWith(prefix, [0x1A, 0x45, 0xDF, 0xA3]),
            ".mp4" or ".m4a" => prefix.Length >= 8 && Encoding.ASCII.GetString(prefix[4..8]) == "ftyp",
            ".mp3" => StartsWithAscii(prefix, "ID3") ||
                      prefix.Length >= 2 && prefix[0] == 0xFF && (prefix[1] & 0xE0) == 0xE0,
            ".aac" => prefix.Length >= 2 && prefix[0] == 0xFF && (prefix[1] & 0xF6) == 0xF0,
            ".json" => FirstTextCharacter(prefix) is '{' or '[',
            ".svg" => PrefixText(prefix).Contains("<svg", StringComparison.OrdinalIgnoreCase),
            ".js" or ".mjs" or ".css" => !prefix.Contains((byte)0),
            _ => false
        };
    }

    private static bool LooksLikeHtml(ReadOnlySpan<byte> prefix)
    {
        var text = PrefixText(prefix).TrimStart('\uFEFF', ' ', '\t', '\r', '\n');
        return text.StartsWith("<!doctype html", StringComparison.OrdinalIgnoreCase) ||
               text.StartsWith("<html", StringComparison.OrdinalIgnoreCase);
    }

    private static char FirstTextCharacter(ReadOnlySpan<byte> prefix)
    {
        var text = PrefixText(prefix).TrimStart('\uFEFF', ' ', '\t', '\r', '\n');
        return text.Length == 0 ? '\0' : text[0];
    }

    private static string PrefixText(ReadOnlySpan<byte> prefix) => Encoding.UTF8.GetString(prefix);
    private static bool StartsWithAscii(ReadOnlySpan<byte> value, string expected) =>
        value.StartsWith(Encoding.ASCII.GetBytes(expected));
    private static bool StartsWith(ReadOnlySpan<byte> value, ReadOnlySpan<byte> expected) =>
        value.StartsWith(expected);
}
