using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using GranblueBrowser.Models;
using System.Runtime.InteropServices.WindowsRuntime;

internal static class Program
{
    [STAThread]
    private static int Main()
    {
        WinRT.ComWrappersSupport.InitializeComWrappers();
        Application.Start(parameters =>
        {
            SynchronizationContext.SetSynchronizationContext(new Microsoft.UI.Dispatching.DispatcherQueueSynchronizationContext(
                Microsoft.UI.Dispatching.DispatcherQueue.GetForCurrentThread()));
            _ = new ProbeApplication();
        });
        return ProbeApplication.Result;
    }
}

internal sealed partial class ProbeApplication : Application
{
    public static int Result = 1;
    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        if (Environment.GetCommandLineArgs().Contains("--response-lifetime"))
        {
            RunResponseLifetimeProbe();
            return;
        }
        var result = 1;
        var root = Path.Combine(Path.GetTempPath(), "Grancypher-cache-webview-" + Guid.NewGuid().ToString("N"));
        var form = new Window { Title = "GBF cache integration probe" };
        var view = new WebView2();
        form.Content = view;
        view.Loaded += async (_, _) =>
        {
            try
            {
                await view.EnsureCoreWebView2Async(await CoreWebView2Environment.CreateWithOptionsAsync(
                    null, Path.Combine(root, "profile"), null));
                await ProbeVersionCleanupAsync(root);
                var cache = new GbfResourceCacheService(Path.Combine(root, "cache"));
                cache.Register(view.CoreWebView2);
                view.CoreWebView2.WebResourceRequested += (_, e) => Console.WriteLine("REQUEST " + e.Request.Uri);
                view.CoreWebView2.WebResourceResponseReceived += (_, e) =>
                {
                    if (!GbfResourceCachePolicy.IsCacheableUrl(e.Request.Uri)) return;
                    Console.WriteLine("RESPONSE " + e.Response.StatusCode + " " + e.Request.Uri);
                    foreach (var header in new[] { "Cookie", "Authorization", "Range" })
                        Console.WriteLine(header + " present=" + e.Request.Headers.Contains(header));
                };
                const string asset = "https://prd-game-a-granbluefantasy.akamaized.net/assets/1790670663/js/vendor/require.js";
                view.CoreWebView2.NavigateToString("<iframe srcdoc=\"<script src='" + asset + "'></script>\"></iframe>");
                for (var i = 0; i < 100 && cache.GetStatistics().Writes == 0; i++) await Task.Delay(200);
                var first = cache.GetStatistics();
                Console.WriteLine("FIRST " + first);
                if (first.Writes == 0) throw new Exception("No asset captured; logs above identify the failed stage.");
                view.CoreWebView2.NavigateToString("<iframe srcdoc=\"<script src='" + asset + "'></script>\"></iframe>");
                for (var i = 0; i < 50 && cache.GetStatistics().Hits == 0; i++) await Task.Delay(200);
                if (cache.GetStatistics().Hits == 0) throw new Exception("No local cache hit on second load.");
                await cache.FlushAsync();
                Console.WriteLine("PASS: iframe resource is captured and served locally on repeat load.");
                if (cache.GetMemoryCacheStatistics().Enabled || cache.GetMemoryCacheStatistics().Bytes != 0)
                    throw new Exception("RAM cache must remain off before explicit enable.");
                cache.ConfigureMemoryCache(true, 32);
                var expectedHits = cache.GetStatistics().Hits;
                for (var request = 0; request < 2; request++)
                {
                    view.CoreWebView2.NavigateToString("<iframe srcdoc=\"<script src='" + asset + "'></script>\"></iframe>");
                    for (var i = 0; i < 100 && cache.GetStatistics().Hits <= expectedHits; i++) await Task.Delay(50);
                    if (cache.GetStatistics().Hits <= expectedHits) throw new Exception("Warm RAM response did not complete.");
                    expectedHits = cache.GetStatistics().Hits;
                    await Task.Delay(50);
                }
                if (cache.GetMemoryCacheStatistics() is not { Entries: 1, Hits: >= 1, Bytes: 15293 })
                    throw new Exception("RAM promotion or response failed: " + cache.GetMemoryCacheStatistics());
                var ramHits = cache.GetMemoryCacheStatistics().Hits;
                await new GbfResourceCacheService(Path.Combine(root, "cache")).ClearAsync();
                var beforeMiss = cache.GetStatistics().Misses;
                view.CoreWebView2.NavigateToString("<iframe srcdoc=\"<script src='" + asset + "'></script>\"></iframe>");
                for (var i = 0; i < 100 && cache.GetStatistics().Misses <= beforeMiss; i++) await Task.Delay(50);
                if (cache.GetStatistics().Misses <= beforeMiss || cache.GetMemoryCacheStatistics().Entries != 0 ||
                    cache.GetMemoryCacheStatistics().Hits != ramHits)
                    throw new Exception("Cross-instance clear served stale RAM.");
                cache.ConfigureMemoryCache(false, 32);
                if (cache.GetMemoryCacheStatistics().Bytes != 0) throw new Exception("Disable retained RAM payload.");
                Console.WriteLine("PASS: real WebView reads verified small resources from RAM; toggle releases payload; cross-instance clear invalidates stale RAM.");
                await ProbeRangeAsync(view.CoreWebView2, cache, Path.Combine(root, "cache"));
                await ProbeCaptureFollowerAsync(view.CoreWebView2, cache, Path.Combine(root, "cache"));
                await MediaCompletionProbe.RunAsync(root);
                await SchedulingProbe.RunAsync(root);
                await PrefetchProbe.RunAsync(root, view.CoreWebView2);
                await DependencyProbe.RunAsync(root, view.CoreWebView2);
                if (Environment.GetCommandLineArgs().Contains("--gesture")) await ProbeGestureScriptAsync(view.CoreWebView2);
                result = 0;
            }
            catch (Exception ex) { Console.WriteLine(ex); }
            finally { form.Close(); }
        };
        form.Closed += (_, _) => { Result = result; Exit(); };
        form.Activate();
    }

    private static async Task ProbeCaptureFollowerAsync(CoreWebView2 core, GbfResourceCacheService cache, string cacheDirectory)
    {
        const string url = "https://prd-game-a-granbluefantasy.akamaized.net/assets/1790670663/js/capture-follower.js";
        var key = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(url))).ToLowerInvariant();
        await cache.JoinCaptureAsync(key);
        core.WebResourceRequested += (_, args) =>
        {
            if (args.Request.Uri != url) return;
            args.Response = core.Environment.CreateWebResourceResponse(new MemoryStream().AsRandomAccessStream(),
                418, "Offline fallback", "Access-Control-Allow-Origin: *\r\nContent-Length: 0\r\n");
        };
        await core.ExecuteScriptAsync($$"""
            window.followerProbe = null;
            fetch({{JsonSerializer.Serialize(url)}}).then(async r => window.followerProbe = {
              status:r.status, cache:r.headers.get('X-Grancypher-Cache'), text:await r.text()})
              .catch(e => window.followerProbe = {error:String(e)});
            """);
        await Task.Delay(100);
        var body = Encoding.UTF8.GetBytes("/* follower fixture */");
        var directory = Path.Combine(cacheDirectory, "ManagedResources", key[..2]);
        Directory.CreateDirectory(directory);
        await File.WriteAllBytesAsync(Path.Combine(directory, key + ".body"), body);
        await File.WriteAllTextAsync(Path.Combine(directory, key + ".json"), JsonSerializer.Serialize(new
        {
            Url = url, ContentType = "text/javascript", AllowOrigin = "*", ExposeHeaders = "X-Grancypher-Cache",
            Length = body.Length, Sha256 = Convert.ToHexString(SHA256.HashData(body)), StoredAt = DateTimeOffset.UtcNow
        }));
        cache.CompleteCapture(key);
        string json = "null";
        for (var i = 0; i < 100 && json == "null"; i++) { await Task.Delay(25); json = await core.ExecuteScriptAsync("window.followerProbe"); }
        using var result = JsonDocument.Parse(json);
        if (result.RootElement.GetProperty("status").GetInt32() != 200 ||
            result.RootElement.GetProperty("cache").GetString() != "HIT" || cache.GetDownloadStatistics().ForegroundMerged < 1)
            throw new Exception("Native capture follower did not reuse completed cache: " + json);
        Console.WriteLine("PASS: real WebView capture follower waits for completed body and uses local response instead of fallback.");
    }

    private static async Task ProbeRangeAsync(CoreWebView2 core, GbfResourceCacheService cache, string cacheDirectory)
    {
        const string url = "https://prd-game-a-granbluefantasy.akamaized.net/assets/1790670663/video/cache-probe.mp4";
        var body = Enumerable.Range(0, 4096).Select(x => (byte)(x % 251)).ToArray();
        Encoding.ASCII.GetBytes("ftyp").CopyTo(body, 4);
        var key = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(url))).ToLowerInvariant();
        var directory = Path.Combine(cacheDirectory, "ManagedResources", key[..2]);
        Directory.CreateDirectory(directory);
        await File.WriteAllBytesAsync(Path.Combine(directory, key + ".body"), body);
        await File.WriteAllTextAsync(Path.Combine(directory, key + ".json"), JsonSerializer.Serialize(new
        {
            Url = url, ContentType = "video/mp4", AllowOrigin = "*", ExposeHeaders = "Content-Range, Accept-Ranges, X-Grancypher-Cache",
            Length = body.Length, Sha256 = Convert.ToHexString(SHA256.HashData(body)), StoredAt = DateTimeOffset.UtcNow
        }));
        await cache.CheckHealthAsync();
        // Unsupported/conditional requests have a local fallback, never a live game/CDN request.
        core.WebResourceRequested += (_, args) =>
        {
            if (args.Request.Uri != url) return;
            args.Response = core.Environment.CreateWebResourceResponse(new MemoryStream().AsRandomAccessStream(),
                args.Request.Method == "OPTIONS" ? 204 : 418, "Offline fallback",
                "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Methods: GET, OPTIONS\r\nAccess-Control-Allow-Headers: Range, If-Range, Authorization\r\nContent-Length: 0\r\n");
        };
        var loaded = new TaskCompletionSource();
        void Done(object? sender, CoreWebView2NavigationCompletedEventArgs args) => loaded.TrySetResult();
        core.NavigationCompleted += Done;
        core.NavigateToString("<!doctype html><body>Offline Range fixture</body>");
        await loaded.Task.WaitAsync(TimeSpan.FromSeconds(10));
        core.NavigationCompleted -= Done;
        var bytesBefore = (await cache.GetDashboardAsync(true)).Cumulative.BytesServed;
        foreach (var spec in new[] { ("bytes=10-19", 206, 10, 10), ("bytes=-7", 206, 4089, 7),
            ("bytes=4090-", 206, 4090, 6), ("bytes=4096-", 416, 0, 0), ("", 200, 0, 4096), ("bytes=1-2,4-5", 418, 0, 0) })
        {
            await core.ExecuteScriptAsync($$"""
                window.rangeProbe = null;
                fetch({{JsonSerializer.Serialize(url)}}, {headers: {{JsonSerializer.Serialize(spec.Item1.Length == 0 ? new Dictionary<string,string>() : new Dictionary<string,string>{{"Range",spec.Item1}})}}})
                  .then(async r => { const a = new Uint8Array(await r.arrayBuffer());
                    window.rangeProbe = {status:r.status, length:a.length, first:a[0] ?? -1, last:a[a.length-1] ?? -1,
                      range:r.headers.get('Content-Range'), cache:r.headers.get('X-Grancypher-Cache')}; })
                  .catch(e => window.rangeProbe = {error:String(e)});
                """);
            string json = "null";
            for (var i = 0; i < 100 && json == "null"; i++) { await Task.Delay(50); json = await core.ExecuteScriptAsync("window.rangeProbe"); }
            using var result = JsonDocument.Parse(json);
            var actual = result.RootElement;
            if (actual.GetProperty("status").GetInt32() != spec.Item2 || actual.GetProperty("length").GetInt32() != spec.Item4 ||
                spec.Item4 > 0 && (actual.GetProperty("first").GetInt32() != body[spec.Item3] ||
                actual.GetProperty("last").GetInt32() != body[spec.Item3 + spec.Item4 - 1]))
                throw new Exception("Range WebView response mismatch: " + json);
            if (spec.Item2 == 206 && actual.GetProperty("range").GetString() != $"bytes {spec.Item3}-{spec.Item3 + spec.Item4 - 1}/4096")
                throw new Exception("Content-Range mismatch: " + json);
            Console.WriteLine("PASS RANGE " + spec.Item1 + " " + json);
        }
        if ((await cache.GetDashboardAsync(true)).Cumulative.BytesServed - bytesBefore != 4119)
            throw new Exception("Range telemetry counted full files rather than delivered intervals.");
        Console.WriteLine("PASS: Range telemetry counts only 4,119 delivered bytes, including zero bytes for 416.");
    }

    private static async Task ProbeVersionCleanupAsync(string root)
    {
        var cacheDirectory = Path.Combine(root, "cleanup");
        var managed = Path.Combine(cacheDirectory, "ManagedResources");
        async Task<string> Seed(string version, string name, DateTimeOffset accessed)
        {
            var url = $"https://prd-game-a-granbluefantasy.akamaized.net/assets/{version}/img/{name}.png";
            var key = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(url))).ToLowerInvariant();
            var directory = Path.Combine(managed, key[..2]);
            Directory.CreateDirectory(directory);
            byte[] body = [137, 80, 78, 71, 13, 10, 26, 10];
            var path = Path.Combine(directory, key + ".body");
            await File.WriteAllBytesAsync(path, body);
            await File.WriteAllTextAsync(Path.Combine(directory, key + ".json"), JsonSerializer.Serialize(new
            {
                Url = url, ContentType = "image/png", AllowOrigin = "*", ExposeHeaders = "",
                Length = body.Length, Sha256 = Convert.ToHexString(SHA256.HashData(body)), StoredAt = accessed
            }));
            File.SetLastWriteTimeUtc(path, accessed.UtcDateTime);
            return path;
        }
        var now = DateTimeOffset.UtcNow;
        var old = await Seed("12345678", "old", now.AddDays(-30));
        var reused = await Seed("12345678", "reused", now.AddDays(-30));
        var recent = await Seed("22345678", "recent", now);
        var cache = new GbfResourceCacheService(cacheDirectory);
        var otherInstance = new GbfResourceCacheService(cacheDirectory);
        await cache.CheckHealthAsync();
        var preview = await cache.GetVersionCleanupPreviewAsync();
        var index = new GbfResourceCacheIndex(managed);
        await index.ApplyTelemetryAsync(new CacheTelemetryDelta(5, 2, 3, 24, 40, 0, 0,
            new Dictionary<string, EntryHitDelta>()));
        if (preview.Versions.Count != 2 || preview.Versions.Single(x => x.Version == "12345678").RecommendKeep ||
            !preview.Versions.Single(x => x.Version == "22345678").RecommendKeep)
            throw new Exception("Version retention recommendations failed.");
        if (!(await cache.DeleteVersionsAsync(preview, [])).Equals(new ResourceCacheCleanupResult(0, 0, 0)) || !File.Exists(old))
            throw new Exception("Empty selection must not delete anything.");
        var addedAfterPreview = await Seed("12345678", "added", now);
        File.SetLastWriteTimeUtc(reused, now.UtcDateTime);
        var result = await otherInstance.DeleteVersionsAsync(preview, ["12345678"]);
        if (result.RemovedFiles != 1 || result.RemovedBytes != 8 || result.SkippedFiles != 1 ||
            File.Exists(old) || !File.Exists(reused) || !File.Exists(recent) || !File.Exists(addedAfterPreview) ||
            !File.Exists(Path.Combine(managed, ".cache-generation")))
            throw new Exception("Cross-instance selective cleanup or stale-preview protection failed.");
        var dashboard = await cache.GetDashboardAsync(true);
        if (dashboard.FileCount != 2 || dashboard.Cumulative.Hits != 5 || dashboard.Cumulative.Writes != 3)
            throw new Exception("Cleanup did not remove its index row or reset lifetime statistics.");
        try
        {
            await new GbfResourceCacheService(Path.Combine(root, "wrong-cache")).DeleteVersionsAsync(preview, ["12345678"]);
            throw new Exception("A foreign-directory preview was accepted.");
        }
        catch (ArgumentException) { }
        await Seed("32345678", "corrupt", now.AddDays(-40));
        var corruptPath = Directory.EnumerateFiles(managed, "*.json", SearchOption.AllDirectories)
            .Single(path => File.ReadAllText(path).Contains("corrupt.png"));
        await File.WriteAllTextAsync(corruptPath, "{broken-json");
        if ((await cache.GetVersionCleanupPreviewAsync()).Versions.Any(x => x.Version == "32345678"))
            throw new Exception("Corrupt metadata entered the cleanup preview.");
        Console.WriteLine("PASS: version preview, recommended retention, empty selection, selective deletion, stale preview, cross-instance generation and statistics.");
    }

    private static async Task ProbeGestureScriptAsync(CoreWebView2 core)
    {
        using var http = new HttpClient { Timeout = TimeSpan.FromSeconds(30) };
        var source = await http.GetStringAsync("https://update.greasyfork.org/scripts/565480/%E9%BC%A0%E6%A0%87%E6%89%8B%E5%8A%BF%20%28Tampermonkey%20%E7%89%88%29.user.js");
        if (UserScriptService.HasUnsupportedPrivilege(source)) throw new Exception("Gesture script uses an unsupported grant.");
        Console.WriteLine("GESTURE SOURCE SHA256 " + Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(source))));
        core.AddWebResourceRequestedFilter("https://gesture-*.grancypher.test/*", CoreWebView2WebResourceContext.All,
            CoreWebView2WebResourceRequestSourceKinds.Document);
        core.WebResourceRequested += (_, args) =>
        {
            if (!new Uri(args.Request.Uri).Host.EndsWith(".grancypher.test", StringComparison.Ordinal)) return;
            args.Response = core.Environment.CreateWebResourceResponse(new MemoryStream(Encoding.UTF8.GetBytes(
                "<!doctype html><html><body><p>Offline userscript test. No game or input automation.</p></body></html>")).AsRandomAccessStream(),
                200, "OK", "Content-Type: text/html; charset=utf-8");
        };
        var menus = 0;
        core.WebMessageReceived += (_, args) =>
        {
            try { if (args.TryGetWebMessageAsString().StartsWith("grancypher:userscript-menu:add:")) menus++; }
            catch (ArgumentException) { }
        };
        var ids = await UserScriptService.RegisterAsync(core, [new UserScriptEntry
        { Id = "gesture-compatibility-probe", Name = "Mouse gesture compatibility probe", Version = "1.1", Source = source }]);
        if (ids.Count != 1) throw new Exception("Gesture script registration failed.");
        async Task Navigate(string host)
        {
            var completion = new TaskCompletionSource<bool>();
            void Done(object? sender, CoreWebView2NavigationCompletedEventArgs args) => completion.TrySetResult(args.IsSuccess);
            core.NavigationCompleted += Done;
            try
            {
                core.Navigate("https://" + host + ".grancypher.test/");
                if (!await completion.Task.WaitAsync(TimeSpan.FromSeconds(15))) throw new Exception("Offline fixture navigation failed.");
                await Task.Delay(200);
            }
            finally { core.NavigationCompleted -= Done; }
        }
        await Navigate("gesture-a");
        var ready = await core.ExecuteScriptAsync("!!window.mouseGesture && mouseGesture.version === '1.1' && !!document.querySelector('canvas')");
        if (ready != "true" || menus != 2) throw new Exception($"Gesture initialization/menu failed: {ready}, menus={menus}.");
        var panel = await core.ExecuteScriptAsync("mouseGesture.settings.open(); !!document.getElementById('mouse-gesture-settings')");
        if (panel != "true") throw new Exception("Gesture settings panel failed.");
        // Call the script's public configuration API, never dispatch any input event.
        await core.ExecuteScriptAsync("mouseGesture.config.strokeWidth = 7; mouseGesture.config.save();");
        await Navigate("gesture-a");
        if (await core.ExecuteScriptAsync("mouseGesture.config.strokeWidth") != "7")
            throw new Exception("Gesture same-origin settings persistence failed.");
        await Navigate("gesture-b");
        if (await core.ExecuteScriptAsync("mouseGesture.config.strokeWidth") != "3")
            throw new Exception("Expected current engine's per-origin storage limitation.");
        Console.WriteLine("PASS: real gesture script v1.1 initializes, creates canvas, registers 2 menus, opens settings and saves same-origin settings.");
        Console.WriteLine("LIMITATION CONFIRMED: settings are not shared between origins. GM_openInTab active options are ignored; popups are windows, not tabs. No mouse/click events were simulated.");
    }
}

namespace GranblueBrowser.Services
{
    internal static class AppServices
    {
        public static void Log(string message) => Console.WriteLine(message);
        public static void Debug(string message) => Console.WriteLine(message);
    }
}
