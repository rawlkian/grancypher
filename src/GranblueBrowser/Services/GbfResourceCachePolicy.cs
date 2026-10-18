namespace GranblueBrowser.Services;

internal static class GbfResourceCachePolicy
{
    internal const string TransientResponseHeader = "X-Grancypher-Transient-Response";
    public static bool HasSafeFreeSpace(long availableBytes, long minimumFreeBytes) =>
        availableBytes >= minimumFreeBytes;

    private static readonly string[] StaticExtensions =
    [
        ".css", ".js", ".mjs", ".png", ".jpg", ".jpeg", ".gif", ".webp", ".svg",
        ".woff", ".woff2", ".ttf", ".otf", ".mp3", ".m4a", ".aac", ".ogg", ".wav",
        ".mp4", ".webm", ".json"
    ];

    public static bool IsCacheableUrl(string address)
    {
        if (!Uri.TryCreate(address, UriKind.Absolute, out var uri) || uri.Scheme != Uri.UriSchemeHttps)
            return false;
        if (!IsGbfAssetHost(uri.Host)) return false;

        var extension = Path.GetExtension(uri.AbsolutePath);
        if (!StaticExtensions.Contains(extension, StringComparer.OrdinalIgnoreCase)) return false;

        var segments = uri.AbsolutePath.Split('/', StringSplitOptions.RemoveEmptyEntries);
        if (segments.Length < 2 ||
            !segments[0].Equals("assets", StringComparison.OrdinalIgnoreCase) &&
            !segments[0].Equals("assets_en", StringComparison.OrdinalIgnoreCase)) return false;
        var versionedPath = segments.Skip(1).Any(segment =>
            segment.Length >= 6 && segment.All(char.IsAsciiDigit));
        return HasSafeVersionQuery(uri.Query, out var versionedQuery) && (versionedPath || versionedQuery);
    }

    public static GbfResourceDescriptor Describe(string address, string contentType = "")
    {
        var uri = new Uri(address, UriKind.Absolute);
        var extension = Path.GetExtension(uri.AbsolutePath).ToLowerInvariant();
        var category = extension switch
        {
            ".png" or ".jpg" or ".jpeg" or ".gif" or ".webp" or ".svg" => "image",
            ".js" or ".mjs" => "script",
            ".css" => "style",
            ".woff" or ".woff2" or ".ttf" or ".otf" => "font",
            ".mp3" or ".m4a" or ".aac" or ".ogg" or ".wav" => "audio",
            ".mp4" or ".webm" => "video",
            ".json" => "data",
            _ when contentType.StartsWith("image/", StringComparison.OrdinalIgnoreCase) => "image",
            _ => "other"
        };

        var version = uri.AbsolutePath.Split('/', StringSplitOptions.RemoveEmptyEntries)
            .Skip(1).FirstOrDefault(segment => segment.Length >= 6 && segment.All(char.IsAsciiDigit));
        if (version is null && uri.Query.Length > 1)
        {
            var item = uri.Query[1..].Split('&', StringSplitOptions.RemoveEmptyEntries).FirstOrDefault();
            if (item is not null)
            {
                var separator = item.IndexOf('=');
                if (separator > 0 && separator < item.Length - 1)
                    version = "query:" + Uri.UnescapeDataString(item[(separator + 1)..]);
                else if (item.Length >= 6 && item.All(char.IsAsciiDigit))
                    version = "query:" + item;
            }
        }
        return new GbfResourceDescriptor(category, version ?? "unknown");
    }

    private static bool IsGbfAssetHost(string host)
    {
        const string prefix = "prd-game-a";
        const string normalSuffix = "-granbluefantasy.akamaized.net";
        const string steamSuffix = "-granbluefantasy-steam.akamaized.net";
        if (!host.StartsWith(prefix, StringComparison.OrdinalIgnoreCase)) return false;
        var suffix = host.EndsWith(steamSuffix, StringComparison.OrdinalIgnoreCase) ? steamSuffix : normalSuffix;
        if (!host.EndsWith(suffix, StringComparison.OrdinalIgnoreCase)) return false;
        var shard = host[prefix.Length..^suffix.Length];
        return shard.Length == 0 || shard.Length <= 2 && shard.All(char.IsAsciiDigit);
    }

    private static bool HasSafeVersionQuery(string query, out bool hasVersion)
    {
        hasVersion = false;
        if (query.Length <= 1) return true;
        if (query[1..].Length >= 6 && query[1..].All(char.IsAsciiDigit))
        {
            hasVersion = true;
            return true;
        }
        foreach (var item in query[1..].Split('&', StringSplitOptions.RemoveEmptyEntries))
        {
                var separator = item.IndexOf('=');
            if (separator <= 0 || separator == item.Length - 1) return false;
            // Parameter names are deliberately limited to plain ASCII cache busters.
            // Encoded or malformed names are treated as unsafe instead of decoded.
            var name = item[..separator];
            var version = name.Equals("v", StringComparison.OrdinalIgnoreCase) ||
                          name.Equals("ver", StringComparison.OrdinalIgnoreCase) ||
                          name.Equals("version", StringComparison.OrdinalIgnoreCase) || name == "_";
            if (!version) return false;
            hasVersion = true;
        }
        return true;
    }
}

internal sealed record GbfResourceDescriptor(string Category, string Version);
