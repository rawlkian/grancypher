using System.Text.Json;

namespace GranblueBrowser.Services;

public sealed partial class GbfResourceCacheService
{
    /// <summary>Read sidecars rather than trusting an index that may be rebuilding.</summary>
    public async Task<ResourceCacheCleanupPreview> GetVersionCleanupPreviewAsync(
        CancellationToken cancellationToken = default)
    {
        await _maintenanceGate.WaitAsync(cancellationToken).ConfigureAwait(false);
        try
        {
            await using var directoryLock = await AcquireDirectoryLockAsync(cancellationToken).ConfigureAwait(false);
            var entries = new List<ResourceCacheCleanupEntry>();
            foreach (var path in Directory.EnumerateFiles(_root, "*.json", new EnumerationOptions
                     { RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint }))
            {
                cancellationToken.ThrowIfCancellationRequested();
                var entry = await ReadCleanupEntryAsync(path, cancellationToken).ConfigureAwait(false);
                if (entry is not null) entries.Add(entry);
            }
            var latestAccess = entries.Count == 0 ? DateTimeOffset.MinValue : entries.Max(x => x.LastAccessAt);
            var cutoff = DateTimeOffset.UtcNow.AddDays(-7);
            var versions = entries.GroupBy(x => x.Version, StringComparer.Ordinal)
                .Select(group => new ResourceCacheVersionPreview(group.Key, group.LongCount(),
                    group.Sum(x => x.Length), group.Max(x => x.LastAccessAt),
                    group.Any(x => x.LastAccessAt >= cutoff || x.LastAccessAt == latestAccess)))
                .OrderByDescending(x => x.LastAccessAt).ToArray();
            return new ResourceCacheCleanupPreview(_root, versions, entries);
        }
        finally { _maintenanceGate.Release(); }
    }

    /// <summary>Delete only the exact files shown in this preview; never auto-clean a version.</summary>
    public async Task<ResourceCacheCleanupResult> DeleteVersionsAsync(ResourceCacheCleanupPreview preview,
        IEnumerable<string> selectedVersions, CancellationToken cancellationToken = default)
    {
        if (!string.Equals(preview.Root, _root, StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("Cleanup preview belongs to a different cache directory.", nameof(preview));
        var selected = new HashSet<string>(selectedVersions, StringComparer.Ordinal);
        var candidates = preview.Entries.Where(x => selected.Contains(x.Version)).ToArray();
        if (candidates.Length == 0) return new ResourceCacheCleanupResult(0, 0, 0);
        await _maintenanceGate.WaitAsync(cancellationToken).ConfigureAwait(false);
        long removed = 0, bytes = 0, skipped = 0;
        try
        {
            await using var directoryLock = await AcquireDirectoryLockAsync(cancellationToken).ConfigureAwait(false);
            // Invalidate pending captures in this and every other instance before removing files.
            WriteCacheGeneration();
            Interlocked.Increment(ref _generation);
            _memoryCache.Clear();
            CancelCaptureFlights();
            InvalidatePrefetchPlans();
            InvalidateDependencyPlans();
            _pageObservations.Clear();
            foreach (var expected in candidates)
            {
                cancellationToken.ThrowIfCancellationRequested();
                var paths = PathsFor(expected.Key);
                var current = await ReadCleanupEntryAsync(paths.Metadata, cancellationToken).ConfigureAwait(false);
                if (current is null || current.Key != expected.Key || current.Version != expected.Version ||
                    current.Sha256 != expected.Sha256 || current.StoredAt != expected.StoredAt ||
                    current.Length != expected.Length || current.LastAccessAt > expected.LastAccessAt)
                {
                    // A stale preview must not delete a newly written or newly used resource.
                    skipped++;
                    continue;
                }
                try
                {
                    File.Delete(paths.Body);
                    removed++;
                    bytes += current.Length;
                    _validatedFiles.TryRemove(expected.Key, out _);
                    File.Delete(paths.Metadata);
                    await TryRemoveIndexAsync(expected.Key).ConfigureAwait(false);
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
                {
                    AppServices.Debug($"Managed cache version cleanup skipped a file: {ex.Message}");
                    if (File.Exists(paths.Body)) skipped++;
                    else await TryRemoveIndexAsync(expected.Key).ConfigureAwait(false);
                }
            }
            return new ResourceCacheCleanupResult(removed, bytes, skipped);
        }
        finally
        {
            Interlocked.Exchange(ref _dashboardDirty, 1);
            InvalidateDiskAvailability();
            _maintenanceGate.Release();
        }
    }

    private async Task<ResourceCacheCleanupEntry?> ReadCleanupEntryAsync(string metadataPath,
        CancellationToken cancellationToken)
    {
        try
        {
            // Only the canonical hash/subdirectory layout is eligible. No sidecar-supplied path
            // is ever used for deletion, and junctions/symlinks are not followed for cleanup.
            var key = Path.GetFileNameWithoutExtension(metadataPath);
            if (key.Length != 64 || key.Any(c => !char.IsAsciiHexDigit(c))) return null;
            var paths = PathsFor(key);
            if (!Path.GetFullPath(metadataPath).Equals(Path.GetFullPath(paths.Metadata), StringComparison.OrdinalIgnoreCase) ||
                (File.GetAttributes(_root) & FileAttributes.ReparsePoint) != 0 ||
                (File.GetAttributes(paths.Directory) & FileAttributes.ReparsePoint) != 0 ||
                (File.GetAttributes(paths.Metadata) & FileAttributes.ReparsePoint) != 0 ||
                (File.GetAttributes(paths.Body) & FileAttributes.ReparsePoint) != 0) return null;
            await using var stream = File.OpenRead(paths.Metadata);
            var metadata = await JsonSerializer.DeserializeAsync<CacheMetadata>(stream, cancellationToken: cancellationToken)
                .ConfigureAwait(false);
            if (metadata is null || !GbfResourceCachePolicy.IsCacheableUrl(metadata.Url) ||
                CacheKey(metadata.Url) != key || metadata.Length <= 0 || metadata.Sha256 is not { Length: 64 }) return null;
            var body = new FileInfo(paths.Body);
            if (!body.Exists || body.Length != metadata.Length) return null;
            var descriptor = GbfResourceCachePolicy.Describe(metadata.Url, metadata.ContentType);
            return new ResourceCacheCleanupEntry(key, descriptor.Version, body.Length, metadata.Sha256,
                metadata.StoredAt, new DateTimeOffset(body.LastWriteTimeUtc));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or ArgumentException)
        {
            return null;
        }
    }
}

public sealed record ResourceCacheVersionPreview(string Version, long FileCount, long Bytes,
    DateTimeOffset LastAccessAt, bool RecommendKeep);
public sealed class ResourceCacheCleanupPreview
{
    internal ResourceCacheCleanupPreview(string root, IReadOnlyList<ResourceCacheVersionPreview> versions,
        IReadOnlyList<ResourceCacheCleanupEntry> entries) => (Root, Versions, Entries) = (root, versions, entries);
    internal string Root { get; }
    internal IReadOnlyList<ResourceCacheCleanupEntry> Entries { get; }
    public IReadOnlyList<ResourceCacheVersionPreview> Versions { get; }
}
internal sealed record ResourceCacheCleanupEntry(string Key, string Version, long Length, string Sha256,
    DateTimeOffset StoredAt, DateTimeOffset LastAccessAt);
public sealed record ResourceCacheCleanupResult(long RemovedFiles, long RemovedBytes, long SkippedFiles);
