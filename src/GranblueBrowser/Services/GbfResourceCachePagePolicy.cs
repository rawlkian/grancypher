namespace GranblueBrowser.Services;

internal static class GbfResourceCachePagePolicy
{
    public const long MaximumPrefetchBytes = 1024 * 1024;
    public static bool IsLearnable(string category) => category is "home" or "quest" or "party" or "inventory";
    public static bool IsGameDocument(string address) => Uri.TryCreate(address, UriKind.Absolute, out var uri) &&
        uri.Scheme == "https" && uri.IsDefaultPort && uri.Host is "game.granbluefantasy.jp" or "gbf.game.mbga.jp";
    public static string Classify(string address)
    {
        if (!IsGameDocument(address)) return "none";
        var uri = new Uri(address);
        // Only the first fixed route token is interpreted. Never retain IDs, query values,
        // full page URLs, battle details, inventory contents or account information.
        var route = uri.Fragment.TrimStart('#', '/').Split(['/', '?', '&'], 2)[0];
        return route switch
        {
            "mypage" => "home", "quest" => "quest", "party" => "party",
            "weapon" or "summon" => "inventory", _ => "blocked"
        };
    }
}
