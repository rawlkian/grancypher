using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

internal static class DependencyProbe
{
    private const string Prefix = "https://prd-game-a-granbluefantasy.akamaized.net/assets/1790670663/js/";
    public static async Task RunAsync(string root, CoreWebView2 core)
    {
        // PrefetchProbe has intercepted every official game-host request with local HTML.
        // These tests use that offline document and a fake CDN client, never gameplay.
        using var handler = new Handler();
        using var client = new HttpClient(handler);
        var directory = Path.Combine(root, "dependencies");
        var cache = new GbfResourceCacheService(directory, () => new(100L << 30, 80L << 30), client);
        cache.Register(core);
        await Task.Delay(100);
        cache.ConfigureDependencyPrefetch(true);
        core.Navigate("https://game.granbluefantasy.jp/#mypage/offline-only");
        await Until(() => cache.GetPrefetchStatistics().Page == "home" && !cache.GetDownloadStatistics().ForegroundBusy);
        if (cache.GetPrefetchStatistics().Enabled || cache.GetMemoryCacheStatistics().Enabled)
            throw new Exception("Dependency prefetch unexpectedly enabled page learning or RAM.");
        cache.ConfigureDependencyPrefetch(false);
        var source = Prefix + "dep-source.js";
        var text = "globalThis.depFixtureExecuted=true; const manifest=" + JsonSerializer.Serialize(
            Enumerable.Range(0, 6).Select(i => new { src = Prefix + "dep-" + i + ".js" }));
        await Seed(directory, source, text);
        await Seed(directory, Prefix + "dep-0.js", "/* already cached */");
        await cache.CheckHealthAsync();
        cache.ObserveDependencySource(source, Encoding.UTF8.GetByteCount(text));
        await cache.RunDependencyPrefetchOnceAsync();
        if (handler.Calls != 0 || cache.GetDependencyPrefetchStatistics().ScannedSources != 0)
            throw new Exception("Disabled feature parsed or downloaded resources.");
        cache.ConfigureDependencyPrefetch(true);
        cache.SetBackgroundDownloadsPaused(true);
        await core.ExecuteScriptAsync($"window.depFetchDone=false; fetch({JsonSerializer.Serialize(source)}).then(r=>r.text()).then(()=>window.depFetchDone=true);");
        await UntilAsync(async () => await core.ExecuteScriptAsync("window.depFetchDone") == "true");
        await cache.RunDependencyPrefetchOnceAsync();
        if (handler.Calls != 0) throw new Exception("Paused dependency prefetch made an HTTP request.");
        cache.SetBackgroundDownloadsPaused(false);
        cache.NoteForegroundRequest();
        await cache.RunDependencyPrefetchOnceAsync();
        if (handler.Calls != 0) throw new Exception("Dependency parser did not yield to foreground activity.");
        await Until(() => !cache.GetDownloadStatistics().ForegroundBusy);
        await cache.RunDependencyPrefetchOnceAsync();
        await Until(() => cache.PendingMediaDownloads == 0);
        if (handler.Calls is < 1 or > 4) throw new Exception("Dependency batch exceeded request bound.");
        await cache.RunDependencyPrefetchOnceAsync();
        await Until(() => cache.PendingMediaDownloads == 0);
        if (handler.Calls != 5 || cache.GetDependencyPrefetchStatistics() is not { ScannedSources: 1, FoundResources: 6, DownloadedResources: 5 } ||
            cache.GetMemoryCacheStatistics().Bytes != 0 || await core.ExecuteScriptAsync("Boolean(window.depFixtureExecuted)") != "false")
            throw new Exception("Native cached source was not safely scanned/deduplicated without code execution: " + cache.GetDependencyPrefetchStatistics());
        Console.WriteLine("PASS: native cached JS triggers explicit dependency downloads; existing body skipped; independent switches, pause, foreground priority, 4-request bound and no JS execution.");

        var sharedSource = Prefix + "dep-shared-source.json";
        var sharedText = JsonSerializer.Serialize(Enumerable.Range(0, 8).Select(i => Prefix + "dep-shared-" + i + ".js"));
        await Seed(directory, sharedSource, sharedText);
        cache.ObserveDependencySource(sharedSource, Encoding.UTF8.GetByteCount(sharedText));
        await cache.RunDependencyPrefetchOnceAsync();
        await Until(() => cache.PendingMediaDownloads == 0);
        await new GbfResourceCacheService(directory).ClearAsync();
        var afterSharedClear = handler.Calls;
        await cache.RunDependencyPrefetchOnceAsync();
        await Until(() => cache.PendingMediaDownloads == 0);
        if (handler.Calls != afterSharedClear) throw new Exception("Cross-instance clear resurrected stale queued references.");
        Console.WriteLine("PASS: another account clearing shared cache invalidates queued dependency candidates.");

        var cancelSource = Prefix + "dep-cancel-source.json";
        await Seed(directory, cancelSource, "{\"src\":\"" + Prefix + "dep-cancel.js\"}");
        handler.Started = new(TaskCreationOptions.RunContinuationsAsynchronously);
        handler.Release = new(TaskCreationOptions.RunContinuationsAsynchronously);
        cache.ObserveDependencySource(cancelSource, new FileInfo(Paths(directory, cancelSource).Body).Length);
        await cache.RunDependencyPrefetchOnceAsync();
        await handler.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
        cache.SetBackgroundDownloadsPaused(true);
        cache.ConfigureDependencyPrefetch(false);
        handler.Release.TrySetResult();
        await Until(() => cache.PendingMediaDownloads == 0);
        if (File.Exists(Paths(directory, Prefix + "dep-cancel.js").Body) ||
            Directory.EnumerateFiles(Path.Combine(directory, "ManagedResources"), "*.tmp", SearchOption.AllDirectories).Any())
            throw new Exception("In-flight toggle-off during pause left a committed or temporary body.");
        Console.WriteLine("PASS: toggle-off invalidates in-flight dependencies even while paused and cleans temporary files.");
        handler.Release = null;
        handler.Started = null;
        cache.SetBackgroundDownloadsPaused(false);
        cache.ConfigureDependencyPrefetch(true);
        await cache.ClearAsync();
        var calls = handler.Calls;
        await cache.RunDependencyPrefetchOnceAsync();
        if (handler.Calls != calls) throw new Exception("Clear resurrected queued dependency work.");
        await core.ExecuteScriptAsync("location.hash='raid/offline-only';");
        await Until(() => cache.GetDependencyPrefetchStatistics().SafetyPaused);
        cache.ObserveDependencySource(cancelSource, 100);
        await cache.RunDependencyPrefetchOnceAsync();
        if (handler.Calls != calls) throw new Exception("Sensitive route permitted dependency prefetch with page learning off.");
        await core.ExecuteScriptAsync("location.hash='mypage';");
        await Until(() => !cache.GetDependencyPrefetchStatistics().SafetyPaused && !cache.GetDownloadStatistics().ForegroundBusy);
        var failSource = Prefix + "dep-fail-source.json";
        await Seed(directory, failSource, "{\"src\":\"" + Prefix + "dep-fail.js\"}");
        handler.Mode = "cookie";
        cache.ObserveDependencySource(failSource, new FileInfo(Paths(directory, failSource).Body).Length);
        await cache.RunDependencyPrefetchOnceAsync();
        await Until(() => cache.PendingMediaDownloads == 0);
        if (File.Exists(Paths(directory, Prefix + "dep-fail.js").Body)) throw new Exception("Set-Cookie dependency response was committed.");
        var bigSource = Prefix + "dep-big-source.json";
        await Seed(directory, bigSource, "{\"src\":\"" + Prefix + "dep-big.js\"}");
        handler.Mode = "large";
        cache.ObserveDependencySource(bigSource, new FileInfo(Paths(directory, bigSource).Body).Length);
        await cache.RunDependencyPrefetchOnceAsync();
        await Until(() => cache.PendingMediaDownloads == 0);
        if (File.Exists(Paths(directory, Prefix + "dep-big.js").Body)) throw new Exception("Oversize dependency response was committed.");
        handler.Mode = "unbounded";
        var streamSource = Prefix + "dep-stream-source.json";
        await Seed(directory, streamSource, "{\"src\":\"" + Prefix + "dep-stream.js\"}");
        cache.ObserveDependencySource(streamSource, new FileInfo(Paths(directory, streamSource).Body).Length);
        await cache.RunDependencyPrefetchOnceAsync();
        await Until(() => cache.PendingMediaDownloads == 0);
        if (File.Exists(Paths(directory, Prefix + "dep-stream.js").Body) ||
            Directory.EnumerateFiles(Path.Combine(directory, "ManagedResources"), "*.tmp", SearchOption.AllDirectories).Any())
            throw new Exception("Unknown-length stream exceeded its bound or left temporary data.");
        cache.ConfigureDependencyPrefetch(false);
        await cache.FlushAsync();
        Console.WriteLine("PASS: clear cancels queued work, protected routes pause independent of learning; Set-Cookie and oversized known/unknown-length bodies rejected.");
    }
    private static (string Body, string Metadata) Paths(string root, string url)
    {
        var key = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(url))).ToLowerInvariant();
        var path = Path.Combine(root, "ManagedResources", key[..2], key);
        return (path + ".body", path + ".json");
    }
    private static async Task Seed(string root, string url, string text)
    {
        var paths = Paths(root, url);
        Directory.CreateDirectory(Path.GetDirectoryName(paths.Body)!);
        var body = Encoding.UTF8.GetBytes(text);
        await File.WriteAllBytesAsync(paths.Body, body);
        await File.WriteAllTextAsync(paths.Metadata, JsonSerializer.Serialize(new
        { Url = url, ContentType = url.EndsWith(".json") ? "application/json" : "text/javascript", AllowOrigin = "*", ExposeHeaders = "",
          Length = body.Length, Sha256 = Convert.ToHexString(SHA256.HashData(body)), StoredAt = DateTimeOffset.UtcNow }));
    }
    private static async Task Until(Func<bool> condition)
    {
        for (var i = 0; i < 200 && !condition(); i++) await Task.Delay(50);
        if (!condition()) throw new Exception("Dependency test timed out.");
    }
    private static async Task UntilAsync(Func<Task<bool>> condition)
    {
        for (var i = 0; i < 200; i++) { if (await condition()) return; await Task.Delay(50); }
        throw new Exception("Native dependency source test timed out.");
    }
    private sealed class Handler : HttpMessageHandler
    {
        public int Calls;
        public string Mode = "normal";
        public TaskCompletionSource? Started, Release;
        protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken token)
        {
            if (request.Headers.Contains("Cookie") || request.Headers.Contains("Authorization")) throw new Exception("Credentials leaked.");
            Interlocked.Increment(ref Calls);
            Started?.TrySetResult();
            if (Release is not null) await Release.Task.WaitAsync(token);
            var response = new HttpResponseMessage(HttpStatusCode.OK)
            { Content = Mode == "unbounded" ? new StreamContent(new UnknownLengthStream()) : new ByteArrayContent(
                Mode == "large" ? Enumerable.Repeat((byte)'x', 1024 * 1024 + 1).ToArray() : "/* dependency fixture */"u8.ToArray()) };
            response.Content.Headers.ContentType = new("text/javascript");
            if (Mode == "cookie") response.Headers.TryAddWithoutValidation("Set-Cookie", "fixture=test");
            return response;
        }
    }
    private sealed class UnknownLengthStream : Stream
    {
        private int _remaining = 1024 * 1024 + 65536;
        public override bool CanRead => true;
        public override bool CanSeek => false;
        public override bool CanWrite => false;
        public override long Length => throw new NotSupportedException();
        public override long Position { get => throw new NotSupportedException(); set => throw new NotSupportedException(); }
        public override int Read(byte[] buffer, int offset, int count)
        { var take = Math.Min(count, _remaining); buffer.AsSpan(offset, take).Fill((byte)'x'); _remaining -= take; return take; }
        public override void Flush() { }
        public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
        public override void SetLength(long value) => throw new NotSupportedException();
        public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
    }
}
