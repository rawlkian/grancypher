using System.Collections.Concurrent;
using System.Text;
using System.Text.Json;

namespace GranblueBrowser.Services;

public sealed partial class GbfResourceCacheService
{
    private volatile bool _dependencyEnabled;
    private long _dependencyEpoch, _dependencyScanned, _dependencyFound, _dependencyDownloaded, _dependencyBytes;
    private readonly ConcurrentDictionary<string, DependencySource> _dependencySources = new();
    private readonly HashSet<string> _dependencySeenSources = new(StringComparer.Ordinal);
    private readonly HashSet<string> _dependencySeenTargets = new(StringComparer.Ordinal);
    private readonly ConcurrentQueue<DependencyPrefetchResource> _dependencyCandidates = new();
    private readonly object _dependencyLock = new();
    private readonly SemaphoreSlim _dependencyGate = new(1, 1);
    private bool PageAwarenessEnabled => _prefetchEnabled || _dependencyEnabled;

    public void ConfigureDependencyPrefetch(bool enabled)
    {
        _dependencyEnabled = enabled;
        InvalidateDependencyPlans();
        if (enabled) RefreshPageContext();
    }
    private void InvalidateDependencyPlans()
    {
        lock (_dependencyLock)
        {
            Interlocked.Increment(ref _dependencyEpoch);
            _dependencySources.Clear();
            _dependencySeenSources.Clear();
            _dependencySeenTargets.Clear();
            _dependencyCandidates.Clear();
        }
    }
    private bool IsDependencyCurrent(long epoch) => _dependencyEnabled && epoch == Interlocked.Read(ref _dependencyEpoch) &&
        GbfResourceCachePagePolicy.IsLearnable(_prefetchPage) && !PageSafetyBlocked;
    private bool IsDependencyCurrent(DependencyPrefetchResource resource) => IsDependencyCurrent(resource.Epoch) &&
        resource.Generation == Interlocked.Read(ref _generation) && resource.SharedGeneration == ReadCacheGeneration();
    internal void ObserveDependencySource(string url, long length)
    {
        if (!_dependencyEnabled || !GbfResourceCachePagePolicy.IsLearnable(_prefetchPage) || PageSafetyBlocked ||
            length is <= 0 or > GbfResourceCacheDependencyParser.MaximumSourceBytes || !GbfResourceCacheDependencyParser.IsSource(url)) return;
        lock (_dependencyLock)
        {
            if (_dependencySources.Count >= 32 || _dependencySeenSources.Count >= 256 || !_dependencySeenSources.Add(url)) return;
            _dependencySources[url] = new(url, length, Interlocked.Read(ref _dependencyEpoch),
                Interlocked.Read(ref _generation), ReadCacheGeneration());
        }
    }
    internal async Task RunDependencyPrefetchOnceAsync(CancellationToken token = default)
    {
        if (!_dependencyEnabled || _backgroundPaused || ForegroundBusy || PageSafetyBlocked ||
            !GbfResourceCachePagePolicy.IsLearnable(_prefetchPage) || !CheckWriteAvailability().CanWrite ||
            !await _dependencyGate.WaitAsync(0, token).ConfigureAwait(false)) return;
        var epoch = Interlocked.Read(ref _dependencyEpoch);
        var generation = Interlocked.Read(ref _generation);
        var sharedGeneration = ReadCacheGeneration();
        bool Current() => IsDependencyCurrent(epoch) && generation == Interlocked.Read(ref _generation) && sharedGeneration == ReadCacheGeneration();
        try
        {
            // Parse at most four bounded sources per round; never block the response path.
            foreach (var url in _dependencySources.Keys.Take(4))
            {
                if (!Current() || ForegroundBusy || _backgroundPaused) return;
                if (!_dependencySources.TryRemove(url, out var source) || source.Epoch != epoch ||
                    source.Generation != generation || source.SharedGeneration != sharedGeneration) continue;
                try
                {
                    var paths = PathsFor(CacheKey(url));
                    await using var sidecar = File.OpenRead(paths.Metadata);
                    var metadata = await JsonSerializer.DeserializeAsync<CacheMetadata>(sidecar, cancellationToken: token).ConfigureAwait(false);
                    if (metadata is null || metadata.Url != url || metadata.Length != source.Length ||
                        !await ValidateEntryAsync(paths, metadata, token).ConfigureAwait(false)) continue;
                    await using var body = File.OpenRead(paths.Body);
                    if (body.Length != source.Length) continue;
                    var bytes = new byte[(int)source.Length];
                    await body.ReadExactlyAsync(bytes, token).ConfigureAwait(false);
                    if (!Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(bytes)).Equals(metadata.Sha256, StringComparison.OrdinalIgnoreCase)) continue;
                    var refs = GbfResourceCacheDependencyParser.Extract(url, new UTF8Encoding(false, true).GetString(bytes));
                    lock (_dependencyLock)
                    {
                        if (!Current()) return;
                        Interlocked.Increment(ref _dependencyScanned);
                        foreach (var target in refs)
                        {
                            if (_dependencySeenTargets.Count >= 128 || !_dependencySeenTargets.Add(target)) continue;
                            _dependencyCandidates.Enqueue(new(target, epoch, generation, sharedGeneration));
                            Interlocked.Increment(ref _dependencyFound);
                        }
                    }
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or DecoderFallbackException)
                { AppServices.Debug($"Static dependency scan skipped: {ex.GetType().Name}."); }
            }
            // Unknown lengths reserve 1 MiB each: at most four requests / 4 MiB per round.
            for (var i = 0; i < 4 && Current() && !_backgroundPaused && !ForegroundBusy && CheckWriteAvailability().CanWrite; i++)
            {
                if (!_dependencyCandidates.TryDequeue(out var candidate)) break;
                if (!IsDependencyCurrent(candidate)) continue;
                var paths = PathsFor(CacheKey(candidate.Url));
                if (File.Exists(paths.Body) && File.Exists(paths.Metadata)) continue;
                QueueBackgroundDownload(candidate.Url, null, 0, candidate);
            }
        }
        finally { _dependencyGate.Release(); }
    }
    public ResourceCacheDependencyStatistics GetDependencyPrefetchStatistics() => new(_dependencyEnabled, PageSafetyBlocked,
        Interlocked.Read(ref _dependencyScanned), Interlocked.Read(ref _dependencyFound), _dependencyCandidates.Count,
        Interlocked.Read(ref _dependencyDownloaded), Interlocked.Read(ref _dependencyBytes));
    private sealed record DependencySource(string Url, long Length, long Epoch, long Generation, string SharedGeneration);
    private sealed record DependencyPrefetchResource(string Url, long Epoch, long Generation, string SharedGeneration);
}
public sealed record ResourceCacheDependencyStatistics(bool Enabled, bool SafetyPaused, long ScannedSources,
    long FoundResources, int PendingReferences, long DownloadedResources, long DownloadedBytes);
