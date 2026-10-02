using GranblueBrowser.Services;

var accepted = new[]
{
    "https://prd-game-a-granbluefantasy.akamaized.net/assets/img/sp/submenu/bg_nav.png?1729002592",
    "https://prd-game-a-granbluefantasy.akamaized.net/assets/1716433987/js/vendor/require.js",
    "https://prd-game-a3-granbluefantasy.akamaized.net/assets_en/img/sp/ui/icon.png?v=42",
    "https://prd-game-a12-granbluefantasy-steam.akamaized.net/assets/audio/bgm.ogg?version=20261002"
};
var rejected = new[]
{
    "https://prd-game-a-granbluefantasy.akamaized.net/assets/img/sp/submenu/bg_nav.png?1729002592&token=secret",
    "https://game.granbluefantasy.jp/api/quest/battle",
    "https://prd-game-a3-granbluefantasy.akamaized.net/assets/img/sp/ui/icon.png",
    "https://prd-game-a3-granbluefantasy.akamaized.net/assets/1716433987/js/app.js?token=secret",
    "http://prd-game-a3-granbluefantasy.akamaized.net/assets/1716433987/img/a.png",
    "https://prd-game-a3-granbluefantasy.akamaized.net.evil.example/assets/1716433987/img/a.png",
    "https://example.akamaized.net/assets/1716433987/img/a.png",
    "https://prd-game-a123-granbluefantasy.akamaized.net/assets/1716433987/img/a.png",
    "https://prd-game-a3-granbluefantasy.akamaized.net/api/1716433987/data.json"
};

foreach (var address in accepted)
    Check(GbfResourceCachePolicy.IsCacheableUrl(address), "expected cacheable: " + address);
foreach (var address in rejected)
    Check(!GbfResourceCachePolicy.IsCacheableUrl(address), "expected bypass: " + address);

Check(GbfResourceContentValidator.IsValid(accepted[2], "image/png",
    [0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A], 8), "valid PNG accepted");
Check(!GbfResourceContentValidator.IsValid(accepted[2], "text/html",
    "<!doctype html><title>502</title>"u8, 32), "HTML error rejected for PNG");
Check(GbfResourceContentValidator.IsValid(
    "https://prd-game-a3-granbluefantasy.akamaized.net/assets/1716433987/data/config.json",
    "application/json", "  {\"ok\":true}"u8, 13), "valid JSON accepted");
Check(!GbfResourceContentValidator.IsValid(accepted[1], "text/javascript",
    "<html>upstream error</html>"u8, 27), "HTML error rejected for JavaScript");
Check(GbfResourceContentValidator.IsValid(
    "https://prd-game-a3-granbluefantasy.akamaized.net/assets/1716433987/audio/bgm.mp3",
    "audio/mpeg", "ID3test"u8, 7), "valid MP3 accepted");

Check(CacheByteRange.Parse("bytes=2-5", 10) == new CacheByteRange(CacheRangeKind.Partial, 2, 4), "closed range");
Check(CacheByteRange.Parse("bytes=5-", 10) == new CacheByteRange(CacheRangeKind.Partial, 5, 5), "open range");
Check(CacheByteRange.Parse("bytes=-3", 10) == new CacheByteRange(CacheRangeKind.Partial, 7, 3), "suffix range");
Check(CacheByteRange.Parse("bytes=-99", 10).Length == 10, "large suffix clamps");
Check(CacheByteRange.Parse("bytes=5-99", 10).Length == 5, "end clamps");
Check(CacheByteRange.Parse("bytes=10-", 10).Kind == CacheRangeKind.Unsatisfiable, "unsatisfiable range");
Check(CacheByteRange.Parse("bytes=-0", 10).Kind == CacheRangeKind.Unsatisfiable, "zero suffix");
foreach (var range in new[] { "bytes=2-1", "bytes=1-2,3-4", "bytes=+1-2", "bytes=999999999999999999999999-", "items=1-2", "bytes=-", "bytes=1--2" })
    Check(CacheByteRange.Parse(range, 10).Kind == CacheRangeKind.Bypass, "unsafe or unsupported range bypasses: " + range);
Check(CacheByteRange.Parse("bytes=2147483648-", 5L * 1024 * 1024 * 1024).Start == 2147483648L, "64-bit ranges");
using (var slice = new CacheSliceStream(new MemoryStream(Enumerable.Range(0, 100).Select(x => (byte)x).ToArray()), 10, 20))
{
    var buffer = new byte[100];
    Check(slice.Read(buffer) == 20 && buffer[0] == 10 && buffer[19] == 29 && slice.Read(buffer) == 0, "slice cannot overread");
    slice.Seek(-2, SeekOrigin.End);
    Check(await slice.ReadAsync(buffer) == 2 && buffer[0] == 28, "async read and relative seek");
    try { slice.Seek(21, SeekOrigin.Begin); throw new InvalidOperationException("out-of-bounds seek accepted"); }
    catch (IOException) { }
}
Console.WriteLine("Resource cache policy, Range and bounded-stream probe passed.");
var ram = new GbfResourceMemoryCache();
Check(!ram.IsEnabled && ram.AdmissionEpoch(1024) is null, "RAM disabled by default");
ram.Configure(true, 32);
var admission = ram.AdmissionEpoch(1024 * 1024)!.Value;
Check(ram.AdmissionEpoch(1024 * 1024 + 1) is null, "large resources never admitted");
ram.Add("hot", "sha", new byte[1024 * 1024], admission);
Check(ram.TryGet("hot", "sha", out _), "probation hit promotes to protected");
for (var i = 0; i < 50; i++) ram.Add("cold" + i, "sha", new byte[1024 * 1024], admission);
Check(ram.GetStatistics().Bytes <= 32L * 1024 * 1024 && ram.TryGet("hot", "sha", out _),
    "SLRU retains protected hot item under a byte-bounded cold scan");
Check(!ram.TryGet("hot", "changed", out _), "changed digest invalidates stale RAM");
ram.Configure(false, 32);
ram.Add("late", "sha", new byte[1024], admission);
Check(ram.GetStatistics().Bytes == 0 && !ram.TryGet("late", "sha", out _), "disable releases retained payload and rejects pending admissions");
ram.Configure(true, 64);
Check(ram.GetStatistics().LimitBytes == 64L * 1024 * 1024, "capacity change applies");
admission = ram.AdmissionEpoch(100)!.Value;
ram.Clear();
ram.Add("late", "sha", new byte[100], admission);
Check(ram.GetStatistics().Entries == 0, "clear invalidates in-flight admission epochs");
await Task.WhenAll(Enumerable.Range(0, 4).Select(worker => Task.Run(() =>
{
    for (var i = 0; i < 500; i++)
    {
        var epoch = ram.AdmissionEpoch(100);
        if (epoch.HasValue) ram.Add("parallel" + worker + "-" + i, "sha", new byte[100], epoch.Value);
        ram.TryGet("parallel" + worker + "-" + i, "sha", out _);
        if (i % 100 == 0) ram.Configure(i % 200 == 0, 32);
    }
})));
Check(ram.GetStatistics().Bytes <= ram.GetStatistics().LimitBytes, "concurrent admission/toggle respects budget");
Console.WriteLine("Optional byte-bounded RAM SLRU probe passed.");
Check(GbfResourceCachePagePolicy.Classify("https://game.granbluefantasy.jp/#mypage/private-id") == "home", "page classification drops route identifiers");
Check(GbfResourceCachePagePolicy.Classify("https://gbf.game.mbga.jp/#quest/list") == "quest", "official alternate host recognized");
foreach (var address in new[] { "https://game.granbluefantasy.jp/#raid/123", "https://game.granbluefantasy.jp/#gacha", "https://game.granbluefantasy.jp/#shop", "https://game.granbluefantasy.jp/#unknown" })
    Check(GbfResourceCachePagePolicy.Classify(address) == "blocked", "unknown or sensitive game route pauses preloading");
foreach (var address in new[] { "http://game.granbluefantasy.jp/#mypage", "https://game.granbluefantasy.jp.evil.test/#mypage", "https://game.granbluefantasy.jp:8443/#mypage" })
    Check(GbfResourceCachePagePolicy.Classify(address) == "none", "non-official page cannot supply learning signals");
Console.WriteLine("Conservative page-awareness policy probe passed.");
const string dependencySource = "https://prd-game-a-granbluefantasy.akamaized.net/assets/1790670663/js/cjs/unit.js";
var references = GbfResourceCacheDependencyParser.Extract(dependencySource, """
    // '/assets/1790670663/img/comment.png'
    /* '/assets/1790670663/img/comment2.png' */
    const manifest = [{src:'../../img/actor.png'}, {src:'/assets/1790670663/img/root.png'},
      {src:'https://prd-game-a2-granbluefantasy.akamaized.net/assets/1790670663/img/shard.png'}];
    const ignored = [Game.imgUri + '/assets/1790670663/img/computed.png',
      Game.imgUri + /* ignored trivia */ '/assets/1790670663/img/comment-concat.png',
      '/assets/1790670663/img/comment-concat2.png' /* ignored trivia */ + suffix,
      '/assets/1790670663/img/prefix.png' + variable, `/assets/1790670663/img/${id}.png`,
      'http://prd-game-a-granbluefantasy.akamaized.net/assets/1790670663/img/http.png',
      'https://evil.test/assets/1790670663/img/a.png', '/assets/1790670663/img/private.png?token=x',
      '/rest/quest.json', '/assets/11111111/img/old.png', '/assets/1790670663/audio/a.mp3',
      'https://user:pass@prd-game-a-granbluefantasy.akamaized.net/assets/1790670663/img/auth.png',
      'https://prd-game-a-granbluefantasy.akamaized.net:8443/assets/1790670663/img/port.png'];
    """);
Check(references.Count == 3 && references.Any(x => x.EndsWith("/img/actor.png")),
    "dependency parser resolves explicit relative/root/CDN refs, rejecting comments, expressions and unsafe URLs");
var manifestRefs = GbfResourceCacheDependencyParser.Extract(dependencySource.Replace("unit.js", "manifest.json"),
    "{\"manifest\":[{\"src\":\"../../img/actor.png\"},{\"src\":\"../../img/actor.png\"}]}");
Check(manifestRefs.Count == 1, "JSON manifests are parsed without evaluation and deduplicated");
Check(GbfResourceCacheDependencyParser.Extract(dependencySource.Replace("unit.js", "manifest.json"), "{invalid").Count == 0,
    "invalid JSON cannot trigger dependency requests");
var inherited = GbfResourceCacheDependencyParser.Extract("https://prd-game-a-granbluefantasy.akamaized.net/assets/js/cjs/unit.js?1790670663",
    "[{src:'/assets/img/sp/cjs/actor.png'}]");
Check(inherited.Count == 1 && inherited[0].EndsWith("actor.png?1790670663"), "unversioned explicit asset reference inherits only actual source version query");
Check(GbfResourceCacheDependencyParser.Extract(dependencySource, new string('x', 1024 * 1024 + 1)).Count == 0,
    "source parsing has a fixed size bound");
Check(GbfResourceCacheDependencyParser.Extract(dependencySource, string.Join(',', Enumerable.Range(0, 100).Select(i => $"'/assets/1790670663/img/{i}.png'"))).Count == 32,
    "each source produces at most 32 references");
Console.WriteLine("Bounded static dependency parser probe passed.");
return;

static void Check(bool condition, string message)
{
    if (!condition) throw new InvalidOperationException(message);
}
