using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Runtime.InteropServices.WindowsRuntime;

internal static class PrefetchProbe
{
    public static async Task RunAsync(string root, CoreWebView2 core)
    {
        // All official game-document URLs below are intercepted with harmless local HTML.
        // No game server, account API, synthesized input, or gameplay is used.
        core.AddWebResourceRequestedFilter("https://game.granbluefantasy.jp/*", CoreWebView2WebResourceContext.All);
        core.WebResourceRequested += (_, e) =>
        {
            if (!e.Request.Uri.StartsWith("https://game.granbluefantasy.jp/", StringComparison.Ordinal)) return;
            var bytes = Encoding.UTF8.GetBytes("<!doctype html><title>Offline route fixture</title><p>Offline only</p>");
            e.Response = core.Environment.CreateWebResourceResponse(new MemoryStream(bytes).AsRandomAccessStream(),
                200, "OK", "Content-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\n");
        };
        var body = Encoding.ASCII.GetBytes("/* learned offline static resource */");
        using var handler = new Handler(body);
        using var client = new HttpClient(handler);
        var directory = Path.Combine(root, "page-prefetch");
        var cache = new GbfResourceCacheService(directory,
            () => new DriveSpaceSnapshot(100L << 30, 80L << 30), client);
        cache.Register(core);
        await Task.Delay(200);
        await Navigate(core, "https://game.granbluefantasy.jp/#mypage/fixture-id");
        if (cache.GetPrefetchStatistics().Enabled || cache.GetPrefetchStatistics().Page != "none")
            throw new Exception("Disabled prefetch learned page context.");
        cache.ConfigurePagePrefetch(true);
        await Until(() => cache.GetPrefetchStatistics().Page == "home");
        await core.ExecuteScriptAsync("location.hash='quest/fixture-id';");
        await Until(() => cache.GetPrefetchStatistics().Page == "quest");
        await core.ExecuteScriptAsync("location.hash='raid/fixture-id';");
        await Until(() => cache.GetPrefetchStatistics().SafetyPaused);
        cache.SetViewActive(core, false);
        if (cache.GetPrefetchStatistics().SafetyPaused) throw new Exception("Inactive pane still vetoes background work.");
        cache.SetViewActive(core, true);
        await Until(() => cache.GetPrefetchStatistics().SafetyPaused);
        Console.WriteLine("PASS: real WebView offline route observer sees hash changes; disabled mode ignores them; sensitive routes pause.");
        core.NavigateToString("<iframe src='https://game.granbluefantasy.jp/#party/fixture-id'></iframe>");
        await Until(() => cache.GetPrefetchStatistics().Page == "party");
        Console.WriteLine("PASS: real WebView iframe reports coarse page category through frame bridge.");

        const string url = "https://prd-game-a-granbluefantasy.akamaized.net/assets/1790670663/js/learned-fixture.js";
        var key = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(url))).ToLowerInvariant();
        var sha = Convert.ToHexString(SHA256.HashData(body));
        var shard = Path.Combine(directory, "ManagedResources", key[..2]);
        Directory.CreateDirectory(shard);
        var bodyPath = Path.Combine(shard, key + ".body");
        await File.WriteAllBytesAsync(bodyPath, body);
        await File.WriteAllTextAsync(Path.Combine(shard, key + ".json"), JsonSerializer.Serialize(new
        { Url = url, ContentType = "text/javascript", AllowOrigin = "*", ExposeHeaders = "", Length = body.Length,
          Sha256 = sha, StoredAt = DateTimeOffset.UtcNow }));
        await cache.CheckHealthAsync();
        var index = new GbfResourceCacheIndex(Path.Combine(directory, "ManagedResources"));
        await index.LearnPagesAsync([new("quest", key, url, body.Length)], [new("home", "quest", 2)]);
        await Navigate(core, "https://game.granbluefantasy.jp/#mypage");
        await Until(() => !cache.GetDownloadStatistics().ForegroundBusy);
        cache.ConfigureMemoryCache(true, 32);
        await cache.RunPagePrefetchOnceAsync();
        if (cache.GetPrefetchStatistics() is not { PredictedPage: "quest", WarmedResources: 1 } ||
            cache.GetMemoryCacheStatistics().Entries != 1 || handler.Calls != 0)
            throw new Exception("Learned next-page disk resource was not warmed without network: " + cache.GetPrefetchStatistics());
        Console.WriteLine("PASS: learned prediction warms verified RAM without downloading an existing file.");
        cache.ConfigureMemoryCache(false, 32);
        File.Delete(bodyPath); // Only the dedicated fixture: retain index to emulate external loss.
        cache.ConfigurePagePrefetch(true);
        cache.SetBackgroundDownloadsPaused(true);
        await cache.RunPagePrefetchOnceAsync();
        if (handler.Calls != 0) throw new Exception("Manual pause allowed prefetch HTTP.");
        cache.SetBackgroundDownloadsPaused(false);
        await cache.RunPagePrefetchOnceAsync();
        await Until(() => cache.PendingMediaDownloads == 0 && handler.Calls > 0);
        if (cache.GetPrefetchStatistics().DownloadedResources != 1 || !File.Exists(bodyPath) ||
            !File.ReadAllBytes(bodyPath).SequenceEqual(body)) throw new Exception("Missing learned resource was not restored safely.");
        Console.WriteLine("PASS: manual pause suppresses prefetch; resume restores only the exact learned static bytes with RAM disabled.");
        File.Delete(bodyPath);
        handler.Started = new(TaskCreationOptions.RunContinuationsAsynchronously);
        handler.Release = new(TaskCreationOptions.RunContinuationsAsynchronously);
        cache.ConfigurePagePrefetch(true);
        await cache.RunPagePrefetchOnceAsync();
        await handler.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
        cache.ConfigurePagePrefetch(false);
        handler.Release.TrySetResult();
        await Until(() => cache.PendingMediaDownloads == 0);
        if (File.Exists(bodyPath) || Directory.EnumerateFiles(shard, "*.tmp").Any())
            throw new Exception("Disabling in-flight prefetch left a body or temporary file.");
        handler.Release = null;
        handler.Changed = true;
        cache.ConfigurePagePrefetch(true);
        await cache.RunPagePrefetchOnceAsync();
        await Until(() => cache.PendingMediaDownloads == 0 && handler.Calls == 3);
        if (File.Exists(bodyPath) || Directory.EnumerateFiles(shard, "*.tmp").Any() || cache.GetPrefetchStatistics().DownloadedResources != 1)
            throw new Exception("Changed learned content was committed or not cleaned.");
        Console.WriteLine("PASS: in-flight disable prevents commit and cleans temporaries; changed SHA-256 is rejected.");
        cache.ConfigurePagePrefetch(false);
        await cache.RunPagePrefetchOnceAsync();
        if (handler.Calls != 3) throw new Exception("Disabled prefetch still downloaded.");
        await cache.ClearAsync();
        if ((await index.GetPagePlanAsync("home")).LearnedResources != 0)
            throw new Exception("Clear retained page associations.");
        await core.ExecuteScriptAsync("location.hash='gacha/fixture-id';");
        cache.ConfigurePagePrefetch(true);
        await Until(() => cache.GetPrefetchStatistics().SafetyPaused);
        await cache.RunPagePrefetchOnceAsync();
        if (handler.Calls != 3) throw new Exception("Sensitive route launched prefetch.");
        cache.ConfigurePagePrefetch(false);
        await cache.FlushAsync();
        Console.WriteLine("PASS: disabling prevents further requests; full clear drops learning; sensitive page does not download.");
    }
    private static async Task Navigate(CoreWebView2 core, string url)
    {
        var completed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        void Done(object? sender, CoreWebView2NavigationCompletedEventArgs args) => completed.TrySetResult();
        core.NavigationCompleted += Done;
        try { core.Navigate(url); await completed.Task.WaitAsync(TimeSpan.FromSeconds(10)); }
        finally { core.NavigationCompleted -= Done; }
    }
    private static async Task Until(Func<bool> condition)
    {
        for (var i = 0; i < 200 && !condition(); i++) await Task.Delay(50);
        if (!condition()) throw new Exception("Page prefetch probe timed out.");
    }
    private sealed class Handler(byte[] body) : HttpMessageHandler
    {
        public int Calls;
        public bool Changed;
        public TaskCompletionSource? Started, Release;
        protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken token)
        {
            Interlocked.Increment(ref Calls);
            Started?.TrySetResult();
            if (Release is not null) await Release.Task.WaitAsync(token);
            var bytes = body.ToArray();
            if (Changed) bytes[^1] ^= 1;
            var response = new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(bytes) };
            response.Content.Headers.ContentType = new("text/javascript");
            response.Headers.TryAddWithoutValidation("Access-Control-Allow-Origin", "*");
            return response;
        }
    }
}
