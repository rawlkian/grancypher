using GranblueBrowser.Services;

static void Check(bool condition, string description)
{
    if (!condition) throw new InvalidOperationException(description);
    Console.WriteLine("PASS: " + description);
}

var root = Path.Combine(Path.GetTempPath(), "Grancypher-index-probe-" + Guid.NewGuid().ToString("N"));
Directory.CreateDirectory(root);
try
{
    var now = DateTimeOffset.UtcNow;
    var index = new GbfResourceCacheIndex(root);
    await index.InitializeAsync();
    var entries = Enumerable.Range(0, 5).Select(i => new CacheIndexEntry(
        $"key-{i}", $"https://prd-game-a1-granbluefantasy.akamaized.net/assets/12345678/img/{i}.png",
        $"ab/key-{i}.body", "image/png", "image", "12345678", 1024L * 1024 * 1024,
        new string('A', 64), now, now, now)).ToArray();
    await index.ReconcileAsync(entries);
    var snapshot = await index.GetSnapshotAsync();
    Check(snapshot.FileCount == 5 && snapshot.TotalBytes == 5L * 1024 * 1024 * 1024,
        "index can describe more than the former 4 GiB limit without eviction");

    await index.ApplyTelemetryAsync(new CacheTelemetryDelta(3, 2, 5, 4096, 8192, 0, 0,
        new Dictionary<string, EntryHitDelta> { ["key-0"] = new(3, now.AddSeconds(1)) }));
    var reopened = new GbfResourceCacheIndex(root);
    snapshot = await reopened.GetSnapshotAsync();
    Check(snapshot.Cumulative.Hits == 3 && snapshot.Cumulative.Misses == 2 &&
          snapshot.Cumulative.BytesServed == 8192, "cumulative statistics survive restart");
    Check(snapshot.Categories.Single().Name == "image" && snapshot.Versions.Single().Name == "12345678",
        "category and GBF version aggregations are persisted");

    var second = new GbfResourceCacheIndex(root);
    await Task.WhenAll(
        reopened.ApplyTelemetryAsync(new CacheTelemetryDelta(1, 0, 0, 0, 100, 0, 0,
            new Dictionary<string, EntryHitDelta>())),
        second.ApplyTelemetryAsync(new CacheTelemetryDelta(1, 0, 0, 0, 100, 0, 0,
            new Dictionary<string, EntryHitDelta>())));
    snapshot = await reopened.GetSnapshotAsync();
    Check(snapshot.Cumulative.Hits == 5, "two instances merge statistics through WAL");
    await reopened.ReconcileAsync(entries.Take(4).ToArray());
    Check((await reopened.GetSnapshotAsync()).FileCount == 4, "reconciliation removes orphaned index rows");
    await reopened.RecordHealthAsync(new ResourceCacheHealthReport(4, 1, 1024));
    Check((await reopened.GetSnapshotAsync()).Health is { CheckedEntries: 4, RemovedEntries: 1 },
        "latest integrity-check result is persisted");

    Check(GbfResourceCachePolicy.HasSafeFreeSpace(2L * 1024 * 1024 * 1024, 2L * 1024 * 1024 * 1024),
        "exactly 2 GiB free permits writes");
    Check(!GbfResourceCachePolicy.HasSafeFreeSpace(2L * 1024 * 1024 * 1024 - 1, 2L * 1024 * 1024 * 1024),
        "below 2 GiB pauses writes");
    Check(GbfResourceCachePolicy.Describe(entries[0].Url).Category == "image" &&
          GbfResourceCachePolicy.Describe(entries[0].Url).Version == "12345678",
        "resource category and version are derived from safe URLs");

    var pageUrl = "https://prd-game-a-granbluefantasy.akamaized.net/assets/12345678/js/page.js";
    var pageKey = Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(pageUrl))).ToLowerInvariant();
    await index.UpsertAsync(new CacheIndexEntry(pageKey, pageUrl, pageKey[..2] + "/" + pageKey + ".body",
        "text/javascript", "script", "12345678", 100, new string('A', 64), now, now, now));
    await index.LearnPagesAsync([new("quest", pageKey, pageUrl, 100),
        new("blocked", "bad", pageUrl, 100), new("home", "bad", "https://evil.test/assets/12345678/a.js", 100)],
        [new("home", "quest", 1)]);
    Check((await index.GetPagePlanAsync("home")).NextPage == "", "one transition does not trigger prediction");
    await index.LearnPagesAsync([], [new("home", "quest", 1), new("blocked", "quest", 99)]);
    var plan = await new GbfResourceCacheIndex(root).GetPagePlanAsync("home");
    Check(plan.NextPage == "quest" && plan.Resources.Single().Key == pageKey && plan.LearnedResources == 1,
        "safe page model survives restart; unsafe observations and transitions are rejected");
    Check((await index.GetPagePlanAsync("blocked")).Resources.Count == 0, "sensitive pages cannot predict");
    await index.RemoveAsync(pageKey);
    Check((await index.GetPagePlanAsync("home")).Resources.Count == 0, "manual resource removal excludes it from preloading");
    await index.LearnPagesAsync(Enumerable.Range(0, 150).Select(i => new PageResourceObservation("party", "bounded-" + i, pageUrl, 100)).ToArray(), []);
    Check((await index.GetPagePlanAsync("home")).LearnedResources == 128, "learning is capped at 128 resources per category");
    await index.ClearAsync();
    plan = await index.GetPagePlanAsync("home");
    Check(plan.NextPage == "" && plan.LearnedResources == 0, "cache clear removes predictions and learned resource associations");

    var corruptRoot = Path.Combine(root, "corrupt");
    Directory.CreateDirectory(corruptRoot);
    await File.WriteAllBytesAsync(Path.Combine(corruptRoot, "cache-index.db"), [1, 2, 3, 4, 5]);
    var rebuilt = new GbfResourceCacheIndex(corruptRoot);
    await rebuilt.InitializeAsync();
    Check(Directory.EnumerateFiles(corruptRoot, "cache-index.db.corrupt-*").Any() &&
          (await rebuilt.GetSnapshotAsync()).FileCount == 0, "corrupt database is backed up and rebuilt");

    Console.WriteLine("All cache index probes passed.");
}
finally
{
    Microsoft.Data.Sqlite.SqliteConnection.ClearAllPools();
    try { Directory.Delete(root, true); } catch (IOException) { }
}

namespace GranblueBrowser.Services
{
    public sealed record ResourceCacheHealthReport(int CheckedEntries, int RemovedEntries, long RemovedBytes);
}
