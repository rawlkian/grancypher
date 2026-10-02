using Microsoft.Data.Sqlite;
using System.Security.Cryptography;
using System.Text;

namespace GranblueBrowser.Services;

internal sealed partial class GbfResourceCacheIndex
{
    public async Task LearnPagesAsync(IReadOnlyCollection<PageResourceObservation> observations,
        IReadOnlyCollection<PageTransitionObservation> transitions, CancellationToken token = default)
    {
        await InitializeAsync(token).ConfigureAwait(false);
        await using var connection = await OpenAsync(token).ConfigureAwait(false);
        await using var transaction = connection.BeginTransaction();
        foreach (var observation in observations)
        {
            if (!GbfResourceCachePagePolicy.IsLearnable(observation.Page) ||
                !GbfResourceCachePolicy.IsCacheableUrl(observation.Url) || observation.Url.Length > 2048 ||
                observation.Length <= 0 || observation.Length > GbfResourceCachePagePolicy.MaximumPrefetchBytes ||
                GbfResourceCachePolicy.Describe(observation.Url).Category is "audio" or "video") continue;
            await using var command = connection.CreateCommand();
            command.Transaction = transaction;
            command.CommandText = """
                INSERT INTO page_resources(page,cache_key,url,byte_length,last_seen) VALUES($page,$key,$url,$length,$utc)
                ON CONFLICT(page,cache_key) DO UPDATE SET url=excluded.url,byte_length=excluded.byte_length,last_seen=excluded.last_seen;
                DELETE FROM page_resources WHERE page=$page AND cache_key NOT IN
                  (SELECT cache_key FROM page_resources WHERE page=$page ORDER BY last_seen DESC LIMIT 128);
                """;
            command.Parameters.AddWithValue("$page", observation.Page);
            command.Parameters.AddWithValue("$key", observation.Key);
            command.Parameters.AddWithValue("$url", observation.Url);
            command.Parameters.AddWithValue("$length", observation.Length);
            command.Parameters.AddWithValue("$utc", DateTimeOffset.UtcNow.ToUnixTimeMilliseconds());
            await command.ExecuteNonQueryAsync(token).ConfigureAwait(false);
        }
        foreach (var transition in transitions)
        {
            if (!GbfResourceCachePagePolicy.IsLearnable(transition.From) ||
                !GbfResourceCachePagePolicy.IsLearnable(transition.To) || transition.From == transition.To) continue;
            await using var command = connection.CreateCommand();
            command.Transaction = transaction;
            command.CommandText = """
                INSERT INTO page_transitions(from_page,to_page,seen,last_seen) VALUES($from,$to,$count,$utc)
                ON CONFLICT(from_page,to_page) DO UPDATE SET seen=MIN(1000,page_transitions.seen+excluded.seen),last_seen=excluded.last_seen;
                """;
            command.Parameters.AddWithValue("$from", transition.From);
            command.Parameters.AddWithValue("$to", transition.To);
            command.Parameters.AddWithValue("$count", Math.Clamp(transition.Count, 1, 1000));
            command.Parameters.AddWithValue("$utc", DateTimeOffset.UtcNow.ToUnixTimeMilliseconds());
            await command.ExecuteNonQueryAsync(token).ConfigureAwait(false);
        }
        await transaction.CommitAsync(token).ConfigureAwait(false);
    }

    public async Task<PagePrefetchPlan> GetPagePlanAsync(string page, CancellationToken token = default)
    {
        if (!GbfResourceCachePagePolicy.IsLearnable(page)) return new("", [], 0);
        await InitializeAsync(token).ConfigureAwait(false);
        await using var connection = await OpenAsync(token).ConfigureAwait(false);
        var next = "";
        await using var count = connection.CreateCommand();
        count.CommandText = "SELECT COUNT(*) FROM page_resources;";
        var learned = Convert.ToInt64(await count.ExecuteScalarAsync(token).ConfigureAwait(false));
        await using (var command = connection.CreateCommand())
        {
            command.CommandText = "SELECT to_page FROM page_transitions WHERE from_page=$page AND seen>=2 AND last_seen>$cutoff ORDER BY seen DESC,last_seen DESC LIMIT 1;";
            command.Parameters.AddWithValue("$page", page);
            command.Parameters.AddWithValue("$cutoff", DateTimeOffset.UtcNow.AddDays(-7).ToUnixTimeMilliseconds());
            next = await command.ExecuteScalarAsync(token).ConfigureAwait(false) as string ?? "";
        }
        if (!GbfResourceCachePagePolicy.IsLearnable(next)) return new("", [], learned);
        var resources = new List<PagePrefetchResource>();
        await using (var command = connection.CreateCommand())
        {
            command.CommandText = """
                SELECT p.cache_key,p.url,p.byte_length,c.sha256 FROM page_resources p
                JOIN cache_entries c ON p.cache_key=c.cache_key AND p.url=c.url
                WHERE p.page=$page AND p.last_seen>$cutoff AND c.byte_length=p.byte_length
                ORDER BY p.last_seen DESC LIMIT 8;
                """;
            command.Parameters.AddWithValue("$page", next);
            command.Parameters.AddWithValue("$cutoff", DateTimeOffset.UtcNow.AddDays(-7).ToUnixTimeMilliseconds());
            await using var reader = await command.ExecuteReaderAsync(token).ConfigureAwait(false);
            while (await reader.ReadAsync(token).ConfigureAwait(false))
            {
                var url = reader.GetString(1);
                var length = reader.GetInt64(2);
                if (GbfResourceCachePolicy.IsCacheableUrl(url) && length is > 0 and <= GbfResourceCachePagePolicy.MaximumPrefetchBytes &&
                    GbfResourceCachePolicy.Describe(url).Category is not ("audio" or "video"))
                {
                    var key = reader.GetString(0);
                    var sha = reader.GetString(3);
                    if (key == Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(url))).ToLowerInvariant() &&
                        sha.Length == 64 && sha.All(char.IsAsciiHexDigit)) resources.Add(new(key, url, length, sha));
                }
            }
        }
        return new(next, resources, learned);
    }
}
internal sealed record PageResourceObservation(string Page, string Key, string Url, long Length);
internal sealed record PageTransitionObservation(string From, string To, int Count);
internal sealed record PagePrefetchResource(string Key, string Url, long Length, string Sha256);
internal sealed record PagePrefetchPlan(string NextPage, IReadOnlyList<PagePrefetchResource> Resources, long LearnedResources);
