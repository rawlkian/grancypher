using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Runtime.InteropServices.WindowsRuntime;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Web.WebView2.Core;

internal sealed partial class ProbeApplication
{
    // Offline exercise of production response ownership. No B/compatibility flags.
    private async void RunResponseLifetimeProbe()
    {
        var root = Path.Combine(Path.GetTempPath(), "Grancypher-response-lifetime-" + Guid.NewGuid().ToString("N"));
        var cacheDirectory = Path.Combine(root, "cache");
        var window = new Window { Title = "Offline response lifetime audit" };
        var view = new WebView2();
        window.Content = view;
        window.Activate();
        try
        {
            await view.EnsureCoreWebView2Async(await CoreWebView2Environment.CreateWithOptionsAsync(null, Path.Combine(root, "profile"), null));
            var core = view.CoreWebView2;
            string? failure = null;
            core.ProcessFailed += (_, e) => failure = $"{e.ProcessFailedKind}/{e.Reason}/0x{unchecked((uint)e.ExitCode):X8}";
            var scripts = Enumerable.Range(0, 10).ToDictionary(i =>
                $"https://prd-game-a-granbluefantasy.akamaized.net/assets/1790670663/js/lifetime-{i}.js",
                i => Encoding.UTF8.GetBytes($"window.fixtureSum=(window.fixtureSum||0)+{i + 1};/*" + new string('x', i == 0 ? 262144 : 32768) + "*/"));
            async Task Seed()
            {
                foreach (var (url, bytes) in scripts)
                {
                    var key = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(url))).ToLowerInvariant();
                    var directory = Path.Combine(cacheDirectory, "ManagedResources", key[..2]);
                    Directory.CreateDirectory(directory);
                    await File.WriteAllBytesAsync(Path.Combine(directory, key + ".body"), bytes);
                    await File.WriteAllTextAsync(Path.Combine(directory, key + ".json"), JsonSerializer.Serialize(new
                    {
                        Url = url, ContentType = "text/javascript", AllowOrigin = "*", ExposeHeaders = "X-Grancypher-Cache",
                        Length = bytes.Length, Sha256 = Convert.ToHexString(SHA256.HashData(bytes)), StoredAt = DateTimeOffset.UtcNow
                    }));
                }
            }
            await Seed();
            var cache = new GbfResourceCacheService(cacheDirectory);
            cache.Register(core);
            await cache.CheckHealthAsync();
            var badResponses = 0;
            core.WebResourceResponseReceived += (_, args) =>
            {
                if (scripts.ContainsKey(args.Request.Uri) && args.Response.StatusCode != 200)
                    Interlocked.Increment(ref badResponses);
            };
            core.AddWebResourceRequestedFilter("*", CoreWebView2WebResourceContext.All);
            core.WebResourceRequested += (_, args) =>
            {
                if (args.Response is not null) return;
                if (args.Request.Uri.StartsWith("https://lifetime.fixture/", StringComparison.Ordinal))
                {
                    var html = "<html><script>window.errors=[];addEventListener('error',e=>errors.push(e.message));</script>" +
                        string.Join("", scripts.Keys.Select(url => $"<script src='{url}'></script>")) +
                        "<script>window.fixtureReady=true;</script></html>";
                    args.Response = core.Environment.CreateWebResourceResponse(
                        new MemoryStream(Encoding.UTF8.GetBytes(html)).AsRandomAccessStream(), 200, "OK", "Content-Type: text/html\r\nCache-Control: no-store");
                }
                else if (scripts.ContainsKey(args.Request.Uri))
                {
                    // Do not mask a failed production cache read with a working body.
                    args.Response = core.Environment.CreateWebResourceResponse(new MemoryStream().AsRandomAccessStream(),
                        503, "Offline cache miss", "Content-Type: text/javascript\r\nCache-Control: no-store");
                }
                else args.Response = core.Environment.CreateWebResourceResponse(new MemoryStream().AsRandomAccessStream(), 404, "Offline", "");
            };
            var gcTicks = 0;
            var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(30) };
            timer.Tick += (_, _) => { GC.Collect(2, GCCollectionMode.Forced, blocking: true, compacting: true); gcTicks++; };
            timer.Start();
            try
            {
                foreach (var phase in new[] { "disk", "ram", "after-clear" })
                {
                    if (phase == "ram") cache.ConfigureMemoryCache(true, 32);
                    if (phase == "after-clear")
                    {
                        await cache.ClearAsync();
                        await Seed();
                        await cache.CheckHealthAsync();
                        cache.ConfigureMemoryCache(false, 32);
                    }
                    for (var round = 0; round < 16; round++)
                    {
                        // Keep Chromium's HTTP cache out of the way so each round
                        // really crosses the production managed response boundary.
                        await core.CallDevToolsProtocolMethodAsync("Network.clearBrowserCache", "{}");
                        var finished = new TaskCompletionSource();
                        void Completed(CoreWebView2 _, CoreWebView2NavigationCompletedEventArgs e)
                        {
                            if (e.IsSuccess) finished.TrySetResult();
                            else finished.TrySetException(new Exception("Navigation failed: " + e.WebErrorStatus));
                        }
                        core.NavigationCompleted += Completed;
                        try
                        {
                            core.Navigate($"https://lifetime.fixture/{phase}/{round}");
                            await finished.Task.WaitAsync(TimeSpan.FromSeconds(15));
                        }
                        finally { core.NavigationCompleted -= Completed; }
                        if (failure is not null) throw new Exception("Renderer failed: " + failure);
                        var result = await core.ExecuteScriptAsync("({ready:window.fixtureReady,sum:window.fixtureSum,errors:window.errors})");
                        using var json = JsonDocument.Parse(result);
                        if (!json.RootElement.GetProperty("ready").GetBoolean() || json.RootElement.GetProperty("sum").GetInt32() != 55 ||
                            json.RootElement.GetProperty("errors").GetArrayLength() != 0)
                            throw new Exception("Script response corrupted: " + result);
                    }
                    Console.WriteLine($"PASS: {phase}; cache={cache.GetStatistics()}; ram={cache.GetMemoryCacheStatistics()}");
                }
            }
            finally { timer.Stop(); }
            if (badResponses != 0 || gcTicks == 0 || cache.GetStatistics().Hits < 480)
                throw new Exception($"Insufficient production response coverage: badResponses={badResponses}; gc={gcTicks}; hits={cache.GetStatistics().Hits}");
            Console.WriteLine($"PASS: response lifetime; runtime={core.Environment.BrowserVersionString}; forcedGC={gcTicks}; no renderer failure; root={root}");
            Result = 0;
        }
        catch (Exception ex) { Console.Error.WriteLine(ex); Result = 1; }
        finally { view.Close(); window.Close(); Environment.Exit(Result); }
    }
}
