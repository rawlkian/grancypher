using System.Net;
using System.Security.Cryptography;

namespace GranblueBrowser.Services;

public sealed partial class GbfResourceCacheService
{
    private static readonly HttpClient MediaClient = new(new HttpClientHandler
    {
        UseCookies = false, AllowAutoRedirect = false, AutomaticDecompression = DecompressionMethods.None
    }) { Timeout = Timeout.InfiniteTimeSpan };
    private readonly HttpClient _mediaClient;
    private readonly SemaphoreSlim _mediaDownloadGate = new(1, 1);
    private readonly HashSet<string> _mediaPending = new(StringComparer.Ordinal);
    private readonly object _mediaLock = new();
    internal int PendingMediaDownloads { get { lock (_mediaLock) return _mediaPending.Count; } }

    private static bool IsMedia(string url) => GbfResourceCachePolicy.Describe(url).Category is "audio" or "video";

    internal void QueueMediaCompletion(string url) => QueueBackgroundDownload(url, null, 0);
    private void QueuePrefetchResource(PagePrefetchResource resource, long epoch) => QueueBackgroundDownload(resource.Url, resource, epoch);

    private void QueueBackgroundDownload(string url, PagePrefetchResource? prefetch, long prefetchEpoch,
        DependencyPrefetchResource? dependency = null)
    {
        if (!GbfResourceCachePolicy.IsCacheableUrl(url) || prefetch is null && dependency is null && !IsMedia(url) ||
            dependency is not null && !IsDependencyCurrent(dependency) ||
            prefetch is not null && !IsPrefetchCurrent(prefetchEpoch) || !CheckWriteAvailability().CanWrite) return;
        var key = CacheKey(url);
        lock (_mediaLock)
        {
            if (_mediaRetryAfter.TryGetValue(key, out var retry) && retry > DateTimeOffset.UtcNow) return;
            _mediaRetryAfter.Remove(key);
            // A bounded queue and one streaming downloader prevent unbounded memory/network use.
            if (_mediaPending.Contains(key)) { Interlocked.Increment(ref _backgroundMerged); return; }
            if (_mediaPending.Count >= 8 || !_mediaPending.Add(key)) return;
        }
        var generation = Interlocked.Read(ref _generation);
        var sharedGeneration = ReadCacheGeneration();
        _ = Task.Run(async () =>
        {
            var acquired = false;
            string? temporary = null;
            FileStream? resourceLease = null;
            var waitedForSharedDownload = false;
            using var deadline = new CancellationTokenSource(TimeSpan.FromMinutes(10));
            var token = deadline.Token;
            var paths = PathsFor(key);
            bool Current() => generation == Interlocked.Read(ref _generation) &&
                sharedGeneration.Equals(ReadCacheGeneration(), StringComparison.Ordinal) &&
                (prefetch is null || IsPrefetchCurrent(prefetchEpoch)) &&
                (dependency is null || IsDependencyCurrent(dependency));
            try
            {
                await _mediaDownloadGate.WaitAsync(token).ConfigureAwait(false);
                acquired = true;
                if (!await WaitForBackgroundTurnAsync(token, Current).ConfigureAwait(false)) return;
                if (!Current() || File.Exists(paths.Body) && File.Exists(paths.Metadata)) return;
                // Cross-instance resource lease: a second account waits for the first to
                // commit, then reuses its body. The stable lock file is never removed.
                Directory.CreateDirectory(paths.Directory);
                while (resourceLease is null)
                {
                    token.ThrowIfCancellationRequested();
                    if (!Current()) return;
                    if (File.Exists(paths.Body) && File.Exists(paths.Metadata))
                    {
                        if (waitedForSharedDownload) Interlocked.Increment(ref _backgroundMerged);
                        return;
                    }
                    if (!await WaitForBackgroundTurnAsync(token, Current).ConfigureAwait(false)) return;
                    try { resourceLease = new FileStream(paths.Body + ".download.lock", FileMode.OpenOrCreate,
                        FileAccess.ReadWrite, FileShare.None, 1, FileOptions.Asynchronous); }
                    catch (IOException) { waitedForSharedDownload = true; await Task.Delay(100, token).ConfigureAwait(false); }
                }
                if (!Current()) return;
                if (File.Exists(paths.Body) && File.Exists(paths.Metadata))
                {
                    if (waitedForSharedDownload) Interlocked.Increment(ref _backgroundMerged);
                    return;
                }
                Interlocked.Increment(ref _backgroundActive);
                using var request = new HttpRequestMessage(HttpMethod.Get, url);
                request.Headers.TryAddWithoutValidation("Accept-Encoding", "identity");
                using var response = await _mediaClient.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, token)
                    .ConfigureAwait(false);
                if (!Current()) return;
                // Never follow a redirect, carry account credentials, or assemble unverified partial bodies.
                if (response.StatusCode != HttpStatusCode.OK || response.Headers.Contains("Set-Cookie") ||
                    response.Content.Headers.ContentRange is not null || response.Content.Headers.ContentEncoding.Count > 0 ||
                    response.Headers.CacheControl is { NoStore: true } or { Private: true })
                {
                    DeferMediaRetry(key, response.StatusCode is HttpStatusCode.NotFound or HttpStatusCode.Gone
                        ? TimeSpan.FromHours(24) : TimeSpan.FromMinutes(5));
                    return;
                }
                var expected = response.Content.Headers.ContentLength;
                if (expected is <= 0) return;
                if ((prefetch is not null || dependency is not null) && expected is > GbfResourceCacheDependencyParser.MaximumResourceBytes) return;
                var space = _driveSpaceProvider();
                if (space.AvailableBytes < MinimumFreeSpace || expected.HasValue && expected > space.AvailableBytes - MinimumFreeSpace)
                {
                    RecordTelemetry(lowSpace: 1);
                    return;
                }
                Directory.CreateDirectory(paths.Directory);
                temporary = paths.Body + "." + Guid.NewGuid().ToString("N") + ".tmp";
                await using var input = await response.Content.ReadAsStreamAsync(token).ConfigureAwait(false);
                var buffer = new byte[64 * 1024];
                var prefix = new byte[512];
                var prefixLength = 0;
                long total = 0;
                using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
                await using (var output = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None,
                                 buffer.Length, FileOptions.Asynchronous | FileOptions.SequentialScan))
                {
                    while (true)
                    {
                        if (!await WaitForBackgroundTurnAsync(token, Current).ConfigureAwait(false)) return;
                        var readLimit = prefetch is not null || dependency is not null
                            ? (int)Math.Min(buffer.Length, GbfResourceCacheDependencyParser.MaximumResourceBytes - total + 1)
                            : buffer.Length;
                        var read = await input.ReadAsync(buffer.AsMemory(0, readLimit), token).ConfigureAwait(false);
                        if (read == 0) break;
                        token.ThrowIfCancellationRequested();
                        if (!Current()) return;
                        // Check the actual drive during large downloads, not only before capture begins.
                        if (_driveSpaceProvider().AvailableBytes - read < MinimumFreeSpace)
                        {
                            RecordTelemetry(lowSpace: 1);
                            return;
                        }
                        total = checked(total + read);
                        if ((prefetch is not null || dependency is not null) && total > GbfResourceCacheDependencyParser.MaximumResourceBytes)
                            throw new InvalidDataException("Prefetch resource exceeds small-file budget.");
                        if (expected.HasValue && total > expected.Value) throw new InvalidDataException("Media exceeds declared length.");
                        hash.AppendData(buffer, 0, read);
                        var take = Math.Min(read, prefix.Length - prefixLength);
                        buffer.AsSpan(0, take).CopyTo(prefix.AsSpan(prefixLength));
                        prefixLength += take;
                        await output.WriteAsync(buffer.AsMemory(0, read), token).ConfigureAwait(false);
                        Interlocked.Add(ref _backgroundBytes, read);
                        if (dependency is not null) Interlocked.Add(ref _dependencyBytes, read);
                    }
                    await output.FlushAsync(token).ConfigureAwait(false);
                }
                var contentType = response.Content.Headers.ContentType?.ToString() ?? "";
                if (expected.HasValue && total != expected.Value ||
                    !GbfResourceContentValidator.IsValid(url, contentType, prefix.AsSpan(0, prefixLength), total))
                    throw new InvalidDataException("Incomplete or invalid media resource.");
                static string Header(HttpResponseMessage r, string name) =>
                    r.Headers.TryGetValues(name, out var values) ? string.Join(", ", values) : "";
                var sha = Convert.ToHexString(hash.GetHashAndReset());
                if (prefetch is not null && (total != prefetch.Length || !sha.Equals(prefetch.Sha256, StringComparison.OrdinalIgnoreCase)))
                    throw new InvalidDataException("Prefetch resource changed since observation.");
                var metadata = new CacheMetadata(url, contentType, Header(response, "Access-Control-Allow-Origin"),
                    Header(response, "Access-Control-Expose-Headers"), total, sha, DateTimeOffset.UtcNow);
                await _maintenanceGate.WaitAsync(token).ConfigureAwait(false);
                try
                {
                    await using var directoryLock = await AcquireDirectoryLockAsync(token).ConfigureAwait(false);
                    if (!Current() || File.Exists(paths.Body) && File.Exists(paths.Metadata)) return;
                    File.Move(temporary, paths.Body, overwrite: false);
                    await WriteMetadataAtomicallyAsync(paths.Metadata, metadata).ConfigureAwait(false);
                    _validatedFiles[key] = new ValidatedFile(total, File.GetLastWriteTimeUtc(paths.Body).Ticks, metadata.Sha256);
                    try { await _index.UpsertAsync(ToIndexEntry(key, paths, metadata, DateTimeOffset.UtcNow), token).ConfigureAwait(false); }
                    catch (Exception ex) { AppServices.Debug($"Media index write deferred: {ex.Message}"); }
                    Interlocked.Increment(ref _writes);
                    if (prefetch is not null) Interlocked.Increment(ref _prefetchDownloaded);
                    if (dependency is not null) Interlocked.Increment(ref _dependencyDownloaded);
                    Interlocked.Add(ref _bytesStored, total);
                    RecordTelemetry(writes: 1, bytesWritten: total);
                    Interlocked.Exchange(ref _dashboardDirty, 1);
                }
                finally { _maintenanceGate.Release(); }
            }
            catch (Exception ex)
            {
                if (Current()) DeferMediaRetry(key, ex is InvalidDataException ? TimeSpan.FromMinutes(30) : TimeSpan.FromMinutes(1));
                AppServices.Debug($"Background static media cache skipped: {ex.GetType().Name}.");
            }
            finally
            {
                if (temporary is not null)
                {
                    try { File.Delete(temporary); }
                    catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
                }
                InvalidateDiskAvailability();
                if (resourceLease is not null)
                {
                    await resourceLease.DisposeAsync().ConfigureAwait(false);
                    Interlocked.Exchange(ref _backgroundActive, 0);
                }
                if (acquired) _mediaDownloadGate.Release();
                lock (_mediaLock) _mediaPending.Remove(key);
            }
        });
    }
}
