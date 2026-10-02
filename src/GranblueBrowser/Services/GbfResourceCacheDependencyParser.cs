using System.Text;
using System.Text.Json;

namespace GranblueBrowser.Services;

// A bounded literal reader, not a JavaScript interpreter. No expressions, inferred
// resource names, IDs, dynamic API responses or executable manifests are evaluated.
internal static class GbfResourceCacheDependencyParser
{
    public const int MaximumSourceBytes = 1024 * 1024;
    public const int MaximumResourceBytes = 1024 * 1024;
    public static bool IsSource(string url) => url.Length <= 2048 && GbfResourceCachePolicy.IsCacheableUrl(url) &&
        new Uri(url).IsDefaultPort && new Uri(url).UserInfo.Length == 0 && new Uri(url).Fragment.Length == 0 &&
        Path.GetExtension(new Uri(url).AbsolutePath).ToLowerInvariant() is ".js" or ".mjs" or ".json";
    public static IReadOnlyList<string> Extract(string sourceUrl, string text)
    {
        if (!IsSource(sourceUrl) || text.Length > MaximumSourceBytes) return [];
        var result = new HashSet<string>(StringComparer.Ordinal);
        var source = new Uri(sourceUrl);
        var version = GbfResourceCachePolicy.Describe(sourceUrl).Version;
        void Add(string literal)
        {
            if (result.Count >= 32 || literal.Length is 0 or > 2048 || literal.Any(char.IsWhiteSpace) ||
                literal.Contains('\\') || literal.Contains('$') || literal.Contains('#')) return;
            if (!Uri.TryCreate(source, literal, out var target) || !target.IsDefaultPort ||
                target.UserInfo.Length != 0 || target.Fragment.Length != 0) return;
            // A relative explicit asset path may inherit only the actual source's cache
            // version query. Never manufacture a version, path, host or resource ID.
            if (!GbfResourceCachePolicy.IsCacheableUrl(target.AbsoluteUri) && target.Query.Length == 0 &&
                target.Host == source.Host && source.Query.Length > 0)
                target = new UriBuilder(target) { Query = source.Query[1..] }.Uri;
            if (!GbfResourceCachePolicy.IsCacheableUrl(target.AbsoluteUri) ||
                GbfResourceCachePolicy.Describe(target.AbsoluteUri).Category is "audio" or "video" ||
                GbfResourceCachePolicy.Describe(target.AbsoluteUri).Version != version ||
                target.AbsoluteUri == sourceUrl) return;
            result.Add(target.AbsoluteUri);
        }
        if (Path.GetExtension(new Uri(sourceUrl).AbsolutePath).Equals(".json", StringComparison.OrdinalIgnoreCase))
        {
            try
            {
                using var document = JsonDocument.Parse(text, new JsonDocumentOptions { MaxDepth = 32 });
                void Visit(JsonElement value)
                {
                    if (result.Count >= 32) return;
                    if (value.ValueKind == JsonValueKind.String) Add(value.GetString()!);
                    else if (value.ValueKind == JsonValueKind.Array) foreach (var item in value.EnumerateArray()) Visit(item);
                    else if (value.ValueKind == JsonValueKind.Object) foreach (var item in value.EnumerateObject()) Visit(item.Value);
                }
                Visit(document.RootElement);
            }
            catch (JsonException) { }
            return result.ToArray();
        }
        var previousToken = '\0';
        int NextToken(int offset)
        {
            while (offset < text.Length)
            {
                if (char.IsWhiteSpace(text[offset])) { offset++; continue; }
                if (offset + 1 < text.Length && text[offset] == '/' && text[offset + 1] == '/')
                { while (offset < text.Length && text[offset] != '\n') offset++; continue; }
                if (offset + 1 < text.Length && text[offset] == '/' && text[offset + 1] == '*')
                { var end = text.IndexOf("*/", offset + 2, StringComparison.Ordinal); if (end < 0) return text.Length; offset = end + 2; continue; }
                break;
            }
            return offset;
        }
        for (var i = 0; i < text.Length && result.Count < 32; i++)
        {
            if (text[i] == '/' && i + 1 < text.Length && text[i + 1] == '/')
            { while (i < text.Length && text[i] != '\n') i++; continue; }
            if (text[i] == '/' && i + 1 < text.Length && text[i + 1] == '*')
            { i = text.IndexOf("*/", i + 2, StringComparison.Ordinal); if (i < 0) break; i++; continue; }
            // Template literals can contain expressions: ignore the entire template.
            if (text[i] == '`')
            { for (i++; i < text.Length && text[i] != '`'; i++) if (text[i] == '\\') i++; previousToken = '`'; continue; }
            if (text[i] is not ('\'' or '"')) { if (!char.IsWhiteSpace(text[i])) previousToken = text[i]; continue; }
            var quote = text[i];
            var builder = new StringBuilder();
            var valid = true;
            for (i++; i < text.Length && text[i] != quote; i++)
            {
                var c = text[i];
                if (c == '\\')
                {
                    if (++i >= text.Length) { valid = false; break; }
                    c = text[i];
                    if (c is not ('/' or '\'' or '"')) valid = false;
                }
                if (builder.Length < 2049) builder.Append(c); else valid = false;
            }
            var after = NextToken(i + 1);
            if (valid && i < text.Length && previousToken != '+' &&
                !(after < text.Length && text[after] == '+')) Add(builder.ToString());
            previousToken = quote;
        }
        return result.ToArray();
    }
}
