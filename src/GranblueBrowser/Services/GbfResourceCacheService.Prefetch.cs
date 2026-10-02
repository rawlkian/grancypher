using System.Collections.Concurrent;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

public sealed partial class GbfResourceCacheService
{
    private volatile bool _prefetchEnabled;
    private string _prefetchPage = "none", _predictedPage = "";
    private long _prefetchEpoch, _prefetchWarmed, _prefetchDownloaded, _learnedResources;
    private readonly ConcurrentDictionary<string, PageResourceObservation> _pageObservations = new();
    private readonly ConcurrentDictionary<(string From, string To), int> _pageTransitions = new();
    private readonly ConcurrentDictionary<string, byte> _prefetchScheduled = new();
    private readonly ConcurrentDictionary<CoreWebView2Frame, byte> _prefetchFrames = new();
    private readonly SemaphoreSlim _prefetchGate = new(1, 1);
    private bool PageSafetyBlocked => PageAwarenessEnabled && _registrations.Values.Any(x => x.Active && x.PageCategory == "blocked");

    // Reparented or closed panes must not indefinitely veto the remaining game view.
    public void SetViewActive(CoreWebView2 view, bool active)
    {
        var registration = GetRegistration(view);
        if (registration is null || registration.Active == active) return;
        registration.Active = active;
        _foregroundLoads.TryRemove(view, out _);
        InvalidatePrefetchPlans();
        InvalidateDependencyPlans();
        if (!active)
        {
            _prefetchPage = _registrations.Values.FirstOrDefault(x => x.Active)?.PageCategory ?? "none";
            return;
        }
        if (!PageAwarenessEnabled) return;
        try { registration.PageCategory = "none"; UpdatePageCategory(view, GbfResourceCachePagePolicy.Classify(view.Source));
            view.PostWebMessageAsString("grancypher:prefetch:report"); }
        catch (Exception ex) when (ex is COMException or InvalidOperationException) { }
    }

    public void ConfigurePagePrefetch(bool enabled)
    {
        _prefetchEnabled = enabled;
        InvalidatePrefetchPlans();
        if (!enabled) { _pageObservations.Clear(); _pageTransitions.Clear(); }
        if (PageAwarenessEnabled) RefreshPageContext();
    }
    private void RefreshPageContext()
    {
        foreach (var view in _registrations.Keys)
        {
            if (GetRegistration(view) is not { Active: true }) continue;
            try { UpdatePageCategory(view, GbfResourceCachePagePolicy.Classify(view.Source)); view.PostWebMessageAsString("grancypher:prefetch:report"); }
            catch (Exception ex) when (ex is COMException or InvalidOperationException) { }
        }
        foreach (var frame in _prefetchFrames.Keys)
        {
            try { frame.PostWebMessageAsString("grancypher:prefetch:report"); }
            catch (Exception ex) when (ex is COMException or InvalidOperationException) { }
        }
    }
    private void InvalidatePrefetchPlans()
    {
        Interlocked.Increment(ref _prefetchEpoch);
        _prefetchScheduled.Clear();
        _predictedPage = "";
    }
    private bool IsPrefetchCurrent(long epoch) => _prefetchEnabled && epoch == Interlocked.Read(ref _prefetchEpoch) &&
        GbfResourceCachePagePolicy.IsLearnable(_prefetchPage) && !PageSafetyBlocked;
    public ResourceCachePrefetchStatistics GetPrefetchStatistics() => new(_prefetchEnabled, _prefetchPage,
        _predictedPage, PageSafetyBlocked, Interlocked.Read(ref _learnedResources),
        Interlocked.Read(ref _prefetchWarmed), Interlocked.Read(ref _prefetchDownloaded));

    internal void UpdatePageCategory(CoreWebView2 view, string category)
    {
        if (!PageAwarenessEnabled || category is not ("none" or "blocked" or "home" or "quest" or "party" or "inventory")) return;
        var registration = GetRegistration(view);
        if (registration is null || !registration.Active || registration.PageCategory == category) return;
        var previous = registration.PageCategory;
        registration.PageCategory = category;
        _prefetchPage = category;
        InvalidatePrefetchPlans();
        InvalidateDependencyPlans();
        NoteForegroundRequest();
        if (_prefetchEnabled && GbfResourceCachePagePolicy.IsLearnable(previous) && GbfResourceCachePagePolicy.IsLearnable(category))
            _pageTransitions.AddOrUpdate((previous, category), 1, (_, n) => Math.Min(1000, n + 1));
    }
    private void ReceivePageCategory(CoreWebView2 view, CoreWebView2WebMessageReceivedEventArgs args)
    {
        if (!PageAwarenessEnabled || !GbfResourceCachePagePolicy.IsGameDocument(args.Source)) return;
        try
        {
            var message = args.TryGetWebMessageAsString();
            const string prefix = "grancypher:prefetch:page:";
            if (message.Length <= 64 && message.StartsWith(prefix, StringComparison.Ordinal)) UpdatePageCategory(view, message[prefix.Length..]);
        }
        catch (ArgumentException) { }
    }
    private async Task RegisterPageObserverAsync(CoreWebView2 view)
    {
        view.SourceChanged += (_, _) => { if (PageAwarenessEnabled) UpdatePageCategory(view, GbfResourceCachePagePolicy.Classify(view.Source)); };
        view.WebMessageReceived += (_, args) => ReceivePageCategory(view, args);
        view.FrameCreated += (_, args) =>
        {
            var frame = args.Frame;
            if (_prefetchFrames.Count >= 32 || !_prefetchFrames.TryAdd(frame, 0)) return;
            frame.WebMessageReceived += (_, message) => ReceivePageCategory(view, message);
            frame.NavigationStarting += (_, navigation) =>
            {
                if (PageAwarenessEnabled && GbfResourceCachePagePolicy.IsGameDocument(navigation.Uri))
                    UpdatePageCategory(view, GbfResourceCachePagePolicy.Classify(navigation.Uri));
            };
            frame.Destroyed += (_, _) => _prefetchFrames.TryRemove(frame, out var removedFrame);
        };
        try
        {
            await view.AddScriptToExecuteOnDocumentCreatedAsync("""
                (() => {
                  if (location.protocol !== 'https:' || !['game.granbluefantasy.jp','gbf.game.mbga.jp'].includes(location.hostname)
                      || (location.port && location.port !== '443') || window.__grancypherPageObserver) return;
                  window.__grancypherPageObserver = true;
                  const report = () => {
                    const route = location.hash.replace(/^#\/?/, '').split(/[/?&]/, 1)[0];
                    const category = ({mypage:'home',quest:'quest',party:'party',weapon:'inventory',summon:'inventory'})[route] || 'blocked';
                    window.chrome?.webview?.postMessage('grancypher:prefetch:page:' + category);
                  };
                  addEventListener('hashchange', report);
                  addEventListener('pageshow', report);
                  window.chrome?.webview?.addEventListener('message', e => { if (e.data === 'grancypher:prefetch:report') report(); });
                  report();
                })();
                """);
        }
        catch (Exception ex) { AppServices.Debug($"Page awareness unavailable: {ex.GetType().Name}."); }
    }
    private void ObservePageResource(Registration registration, string url, long length)
    {
        if (!_prefetchEnabled || !GbfResourceCachePagePolicy.IsLearnable(registration.PageCategory) ||
            length is <= 0 or > GbfResourceCachePagePolicy.MaximumPrefetchBytes || url.Length > 2048 ||
            !GbfResourceCachePolicy.IsCacheableUrl(url) || IsMedia(url)) return;
        var key = CacheKey(url);
        if (_pageObservations.Count < 256)
            _pageObservations[registration.PageCategory + ":" + key] = new(registration.PageCategory, key, url, length);
    }
    private async Task RunPrefetchLoopAsync()
    {
        using var timer = new PeriodicTimer(TimeSpan.FromSeconds(5));
        while (await timer.WaitForNextTickAsync().ConfigureAwait(false))
        {
            try { await RunPagePrefetchOnceAsync().ConfigureAwait(false); }
            catch (Exception ex) { AppServices.Debug($"Optional page prefetch skipped: {ex.GetType().Name}."); }
            try { await RunDependencyPrefetchOnceAsync().ConfigureAwait(false); }
            catch (Exception ex) { AppServices.Debug($"Optional dependency prefetch skipped: {ex.GetType().Name}."); }
        }
    }
    internal async Task RunPagePrefetchOnceAsync(CancellationToken token = default)
    {
        if (!_prefetchEnabled || !await _prefetchGate.WaitAsync(0, token).ConfigureAwait(false)) return;
        var epoch = Interlocked.Read(ref _prefetchEpoch);
        var generation = Interlocked.Read(ref _generation);
        var sharedGeneration = ReadCacheGeneration();
        try
        {
            var observations = new List<PageResourceObservation>();
            foreach (var key in _pageObservations.Keys)
                if (_pageObservations.TryRemove(key, out var item)) observations.Add(item);
            var transitions = new List<PageTransitionObservation>();
            foreach (var key in _pageTransitions.Keys)
                if (_pageTransitions.TryRemove(key, out var count)) transitions.Add(new(key.From, key.To, count));
            // Serialize learning with clears so old batches cannot repopulate a cleared model.
            await _maintenanceGate.WaitAsync(token).ConfigureAwait(false);
            try
            {
                await using var directoryLock = await AcquireDirectoryLockAsync(token).ConfigureAwait(false);
                if (!_prefetchEnabled || generation != Interlocked.Read(ref _generation) || sharedGeneration != ReadCacheGeneration()) return;
                if (observations.Count > 0 || transitions.Count > 0)
                    await _index.LearnPagesAsync(observations, transitions, token).ConfigureAwait(false);
            }
            finally { _maintenanceGate.Release(); }
            if (!IsPrefetchCurrent(epoch) || _backgroundPaused || ForegroundBusy) return;
            var plan = await _index.GetPagePlanAsync(_prefetchPage, token).ConfigureAwait(false);
            if (!IsPrefetchCurrent(epoch)) return;
            _predictedPage = plan.NextPage;
            Interlocked.Exchange(ref _learnedResources, plan.LearnedResources);
            long budget = 4L * 1024 * 1024;
            foreach (var resource in plan.Resources)
            {
                if (!IsPrefetchCurrent(epoch) || _backgroundPaused || ForegroundBusy) return;
                if (resource.Length > budget || !_prefetchScheduled.TryAdd(resource.Key, 0)) continue;
                budget -= resource.Length;
                var paths = PathsFor(resource.Key);
                if (File.Exists(paths.Body) && File.Exists(paths.Metadata))
                {
                    if (_memoryCache.AdmissionEpoch(resource.Length) is not { } admission || _memoryCache.Contains(resource.Key, resource.Sha256)) continue;
                    await using var metadataStream = File.OpenRead(paths.Metadata);
                    var metadata = await System.Text.Json.JsonSerializer.DeserializeAsync<CacheMetadata>(metadataStream, cancellationToken: token);
                    if (metadata is null || metadata.Url != resource.Url || metadata.Sha256 != resource.Sha256 || metadata.Length != resource.Length ||
                        !await ValidateEntryAsync(paths, metadata, token).ConfigureAwait(false)) continue;
                    await using var bodyStream = File.OpenRead(paths.Body);
                    if (bodyStream.Length != resource.Length) continue;
                    var bytes = new byte[(int)resource.Length];
                    await bodyStream.ReadExactlyAsync(bytes, token).ConfigureAwait(false);
                    if (bytes.LongLength == resource.Length && Convert.ToHexString(SHA256.HashData(bytes)).Equals(resource.Sha256, StringComparison.OrdinalIgnoreCase) &&
                        IsPrefetchCurrent(epoch))
                    {
                        _memoryCache.Add(resource.Key, resource.Sha256, bytes, admission);
                        if (_memoryCache.Contains(resource.Key, resource.Sha256)) Interlocked.Increment(ref _prefetchWarmed);
                    }
                }
                else QueuePrefetchResource(resource, epoch);
            }
        }
        finally { _prefetchGate.Release(); }
    }
}

public sealed record ResourceCachePrefetchStatistics(bool Enabled, string Page, string PredictedPage, bool SafetyPaused,
    long LearnedResources, long WarmedResources, long DownloadedResources);
