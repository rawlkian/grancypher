using System.Collections.Concurrent;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.WindowsRuntime;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

/// <summary>
/// A conservative, host-managed cache for immutable GBF CDN assets.
/// Requests that do not satisfy every safety check always continue to the network.
/// </summary>
public sealed partial class GbfResourceCacheService
{
    public const long MinimumFreeSpace = 2L * 1024 * 1024 * 1024;
    private const long MaximumEntrySize = 123L * 1024 * 1024;
    private readonly string _root;
    private readonly GbfResourceCacheIndex _index;
    private readonly GbfResourceMemoryCache _memoryCache = new();
    private readonly object _memoryGenerationLock = new();
    private string? _memorySharedGeneration;
    private readonly Func<DriveSpaceSnapshot> _driveSpaceProvider;
    private readonly SemaphoreSlim _maintenanceGate = new(1, 1);
    private readonly SemaphoreSlim _flushGate = new(1, 1);
    private readonly SemaphoreSlim _dashboardGate = new(1, 1);
    private readonly ConcurrentDictionary<CoreWebView2, Registration> _registrations = new();
    private readonly ConcurrentDictionary<string, ValidatedFile> _validatedFiles = new();
    private readonly object _telemetryLock = new();
    private readonly Dictionary<string, EntryHitDelta> _pendingEntryHits = new(StringComparer.Ordinal);
    private readonly object _diskSpaceLock = new();
    private ResourceCacheWriteAvailability? _cachedAvailability;
    private CacheIndexSnapshot? _cachedIndexSnapshot;
    private int _dashboardDirty = 1;
    private DateTimeOffset _availabilityExpires;
    private long _pendingHits, _pendingMisses, _pendingWrites, _pendingBytesWritten,
        _pendingBytesServed, _pendingInvalidEntries, _pendingLowSpaceEvents, _pendingEventCount;
    private long _hits;
    private long _misses;
    private long _writes;
    private long _bytesStored;
    private long _invalidEntries;
    private long _generation;
    private readonly ConcurrentDictionary<string, byte> _reportedBypassReasons = new();

    public GbfResourceCacheService(string cacheDirectory)
        : this(cacheDirectory, null) { }

    internal GbfResourceCacheService(string cacheDirectory, Func<DriveSpaceSnapshot>? driveSpaceProvider,
        HttpClient? mediaClient = null)
    {
        _root = Path.Combine(cacheDirectory, "ManagedResources");
        _index = new GbfResourceCacheIndex(_root);
        _driveSpaceProvider = driveSpaceProvider ?? ReadDriveSpace;
        _mediaClient = mediaClient ?? MediaClient;
        _ = RunTelemetryLoopAsync();
        _ = RunPrefetchLoopAsync();
    }

    public void Register(CoreWebView2 webView)
    {
        if (_registrations.ContainsKey(webView)) return;

        try { Directory.CreateDirectory(_root); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            AppServices.Log($"Managed GBF cache unavailable: {ex.Message}");
            return;
        }

        var registration = new Registration();
        if (!_registrations.TryAdd(webView, registration)) return;

        try
        {
            webView.AddWebResourceRequestedFilter("https://prd-game-a*-granbluefantasy.akamaized.net/assets*",
                CoreWebView2WebResourceContext.All, CoreWebView2WebResourceRequestSourceKinds.Document);
            webView.AddWebResourceRequestedFilter("https://prd-game-a*-granbluefantasy-steam.akamaized.net/assets*",
                CoreWebView2WebResourceContext.All, CoreWebView2WebResourceRequestSourceKinds.Document);
            // WinRT may project the event sender as a different managed wrapper for the same
            // native WebView. Use the registered wrapper so dictionary lookup stays stable.
            webView.WebResourceRequested += (_, args) => OnWebResourceRequested(webView, args);
            webView.WebResourceResponseReceived += (_, args) => OnWebResourceResponseReceived(webView, args);
            webView.NavigationStarting += (_, _) => NoteNavigation(webView, true);
            webView.NavigationCompleted += (_, _) => NoteNavigation(webView, false);
            _ = RegisterPageObserverAsync(webView);
        }
        catch (Exception ex)
        {
            _registrations.TryRemove(webView, out _);
            AppServices.Log($"Managed GBF cache registration failed: {ex.Message}");
        }
    }

    public void BeginRefresh(CoreWebView2 webView) =>
        GetRegistration(webView)?.RefreshUntil = DateTimeOffset.UtcNow.AddSeconds(30);

    public bool IsRegistered => !_registrations.IsEmpty;

    public void ConfigureMemoryCache(bool enabled, int limitMiB = 64)
    {
        _memoryCache.Configure(enabled, limitMiB);
        InvalidatePrefetchPlans();
    }
    public ResourceMemoryCacheStatistics GetMemoryCacheStatistics() => _memoryCache.GetStatistics();

    public ResourceCacheStatistics GetStatistics() => new(
        Interlocked.Read(ref _hits), Interlocked.Read(ref _misses), Interlocked.Read(ref _writes),
        Interlocked.Read(ref _bytesStored), Interlocked.Read(ref _invalidEntries));

    public ResourceCacheWriteAvailability CheckWriteAvailability()
    {
        lock (_diskSpaceLock)
        {
            if (_cachedAvailability is not null && DateTimeOffset.UtcNow < _availabilityExpires)
                return _cachedAvailability;
            try
            {
                var space = _driveSpaceProvider();
                _cachedAvailability = new ResourceCacheWriteAvailability(
                    GbfResourceCachePolicy.HasSafeFreeSpace(space.AvailableBytes, MinimumFreeSpace),
                    space.AvailableBytes, space.TotalBytes,
                    MinimumFreeSpace, true);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException)
            {
                AppServices.Debug($"Managed cache disk-space check failed: {ex.Message}");
                // Failure of the safety telemetry must not block an otherwise working sidecar cache.
                _cachedAvailability = new ResourceCacheWriteAvailability(true, -1, -1, MinimumFreeSpace, false);
            }
            _availabilityExpires = DateTimeOffset.UtcNow.AddSeconds(10);
            return _cachedAvailability;
        }
    }

    public async Task<ResourceCacheDashboard> GetDashboardAsync(bool refreshAggregates = false,
        CancellationToken cancellationToken = default)
    {
        await FlushAsync(cancellationToken).ConfigureAwait(false);
        CacheIndexSnapshot snapshot;
        await _dashboardGate.WaitAsync(cancellationToken).ConfigureAwait(false);
        try
        {
            if (refreshAggregates || _cachedIndexSnapshot is null || Interlocked.Exchange(ref _dashboardDirty, 0) != 0)
                _cachedIndexSnapshot = await _index.GetSnapshotAsync(cancellationToken).ConfigureAwait(false);
            else
                _cachedIndexSnapshot = _cachedIndexSnapshot with
                {
                    Cumulative = await _index.GetCountersAsync(cancellationToken).ConfigureAwait(false)
                };
            snapshot = _cachedIndexSnapshot;
        }
        catch (Exception ex)
        {
            AppServices.Debug($"Managed cache dashboard index unavailable: {ex.Message}");
            var files = Directory.Exists(_root)
                ? Directory.EnumerateFiles(_root, "*.body", SearchOption.AllDirectories).Select(path => new FileInfo(path)).ToArray()
                : [];
            snapshot = new CacheIndexSnapshot(files.LongLength, files.Sum(file => file.Length),
                new CacheCumulativeStatistics(0, 0, 0, 0, 0, 0, 0), [], [], null);
        }
        finally { _dashboardGate.Release(); }
        return new ResourceCacheDashboard(GetStatistics(), snapshot.Cumulative, snapshot.FileCount,
            snapshot.TotalBytes, snapshot.Categories, snapshot.Versions, CheckWriteAvailability(), snapshot.Health);
    }

    public async Task FlushAsync(CancellationToken cancellationToken = default)
    {
        if (!await _flushGate.WaitAsync(0, cancellationToken).ConfigureAwait(false)) return;
        try
        {
            CacheTelemetryDelta delta;
            lock (_telemetryLock)
            {
                delta = new CacheTelemetryDelta(_pendingHits, _pendingMisses, _pendingWrites,
                    _pendingBytesWritten, _pendingBytesServed, _pendingInvalidEntries, _pendingLowSpaceEvents,
                    new Dictionary<string, EntryHitDelta>(_pendingEntryHits));
                _pendingHits = _pendingMisses = _pendingWrites = _pendingBytesWritten = 0;
                _pendingBytesServed = _pendingInvalidEntries = _pendingLowSpaceEvents = _pendingEventCount = 0;
                _pendingEntryHits.Clear();
            }
            if (delta.IsEmpty) return;
            try { await _index.ApplyTelemetryAsync(delta, cancellationToken).ConfigureAwait(false); }
            catch (Exception ex)
            {
                // Put counters back so a transient WAL lock does not lose cumulative data.
                Requeue(delta);
                AppServices.Debug($"Managed cache telemetry flush deferred: {ex.Message}");
            }
        }
        finally { _flushGate.Release(); }
    }

    public async Task<ResourceCacheHealthReport> CheckHealthAsync(CancellationToken cancellationToken = default)
    {
        await _maintenanceGate.WaitAsync(cancellationToken);
        try
        {
            _memoryCache.Clear();
            CancelCaptureFlights();
            Directory.CreateDirectory(_root);
            await using var directoryLock = await AcquireDirectoryLockAsync(cancellationToken).ConfigureAwait(false);
            var checkedEntries = 0;
            var removedEntries = 0;
            long removedBytes = 0;
            var referencedBodies = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var validEntries = new List<CacheIndexEntry>();
            foreach (var metadataPath in Directory.EnumerateFiles(_root, "*.json", SearchOption.AllDirectories))
            {
                cancellationToken.ThrowIfCancellationRequested();
                checkedEntries++;
                var paths = new CachePaths(Path.GetDirectoryName(metadataPath)!,
                    Path.ChangeExtension(metadataPath, ".body"), metadataPath);
                referencedBodies.Add(paths.Body);
                CacheMetadata? metadata = null;
                try
                {
                    await using var stream = File.OpenRead(metadataPath);
                    metadata = await JsonSerializer.DeserializeAsync<CacheMetadata>(stream, cancellationToken: cancellationToken);
                }
                catch (Exception ex) when (ex is IOException or JsonException or UnauthorizedAccessException) { }
                var key = Path.GetFileNameWithoutExtension(paths.Body);
                if (metadata is not null && GbfResourceCachePolicy.IsCacheableUrl(metadata.Url) &&
                    CacheKey(metadata.Url).Equals(key, StringComparison.Ordinal) &&
                    await ValidateEntryAsync(paths, metadata, cancellationToken))
                {
                    validEntries.Add(ToIndexEntry(key, paths, metadata, DateTimeOffset.UtcNow));
                    continue;
                }
                removedBytes += File.Exists(paths.Body) ? new FileInfo(paths.Body).Length : 0;
                DeleteEntry(paths);
                removedEntries++;
                Interlocked.Increment(ref _invalidEntries);
                RecordTelemetry(invalid: 1);
            }

            foreach (var bodyPath in Directory.EnumerateFiles(_root, "*.body", SearchOption.AllDirectories))
            {
                cancellationToken.ThrowIfCancellationRequested();
                if (referencedBodies.Contains(bodyPath)) continue;
                try
                {
                    removedBytes += new FileInfo(bodyPath).Length;
                    File.Delete(bodyPath);
                    removedEntries++;
                    Interlocked.Increment(ref _invalidEntries);
                    RecordTelemetry(invalid: 1);
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
            }
            foreach (var temporary in Directory.EnumerateFiles(_root, "*.tmp", SearchOption.AllDirectories))
            {
                cancellationToken.ThrowIfCancellationRequested();
                try
                {
                    removedBytes += new FileInfo(temporary).Length;
                    File.Delete(temporary);
                    removedEntries++;
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
            }
            var report = new ResourceCacheHealthReport(checkedEntries, removedEntries, removedBytes);
            try
            {
                await _index.ReconcileAsync(validEntries, cancellationToken).ConfigureAwait(false);
                await _index.RecordHealthAsync(report, cancellationToken).ConfigureAwait(false);
                Interlocked.Exchange(ref _dashboardDirty, 1);
            }
            catch (Exception ex) { AppServices.Debug($"Managed cache index reconciliation failed: {ex.Message}"); }
            return report;
        }
        finally { _maintenanceGate.Release(); }
    }

    public async Task ClearAsync()
    {
        await _maintenanceGate.WaitAsync();
        await _flushGate.WaitAsync();
        try
        {
            Directory.CreateDirectory(_root);
            await using var directoryLock = await AcquireDirectoryLockAsync().ConfigureAwait(false);
            foreach (var path in Directory.EnumerateFiles(_root, "*", SearchOption.AllDirectories)
                         .Where(path => path.EndsWith(".body", StringComparison.OrdinalIgnoreCase) ||
                                        path.EndsWith(".json", StringComparison.OrdinalIgnoreCase) ||
                                        path.EndsWith(".tmp", StringComparison.OrdinalIgnoreCase)))
            {
                try { File.Delete(path); }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
            WriteCacheGeneration();
            try { await _index.ClearAsync().ConfigureAwait(false); }
            catch (Exception ex) { AppServices.Debug($"Managed cache index clear failed: {ex.Message}"); }
            lock (_telemetryLock)
            {
                _pendingHits = _pendingMisses = _pendingWrites = _pendingBytesWritten = 0;
                _pendingBytesServed = _pendingInvalidEntries = _pendingLowSpaceEvents = _pendingEventCount = 0;
                _pendingEntryHits.Clear();
            }
            Interlocked.Exchange(ref _dashboardDirty, 1);
        }
        finally
        {
            Interlocked.Increment(ref _generation);
            _validatedFiles.Clear();
            _memoryCache.Clear();
            CancelCaptureFlights();
            InvalidatePrefetchPlans();
            InvalidateDependencyPlans();
            _pageObservations.Clear();
            _pageTransitions.Clear();
            Interlocked.Exchange(ref _learnedResources, 0);
            _flushGate.Release();
            _maintenanceGate.Release();
        }
    }

    private async void OnWebResourceRequested(CoreWebView2 sender, CoreWebView2WebResourceRequestedEventArgs args)
    {
        if (!IsSafeRequest(args.Request, allowRange: true) ||
            HasConditionalRequest(args.Request)) return;
        var registration = GetRegistration(sender);
        if (registration is null || registration.RefreshUntil > DateTimeOffset.UtcNow) return;
        NoteForegroundRequest();

        var deferral = args.GetDeferral();
        try
        {
            var key = CacheKey(args.Request.Uri);
            if (_memoryCache.IsEnabled) lock (_memoryGenerationLock)
            {
                var shared = ReadCacheGeneration();
                if (_memorySharedGeneration != shared) { _memoryCache.Clear(); _memorySharedGeneration = shared; }
            }
            var memoryGeneration = Interlocked.Read(ref _generation);
            var paths = PathsFor(key);
            var joinedCapture = false;
            if ((!File.Exists(paths.Body) || !File.Exists(paths.Metadata)) &&
                string.IsNullOrEmpty(HeaderOrEmpty(args.Request.Headers, "Range")) && !IsMedia(args.Request.Uri))
                joinedCapture = await JoinCaptureAsync(key);
            if (!File.Exists(paths.Body) || !File.Exists(paths.Metadata))
            {
                _memoryCache.Remove(key);
                Interlocked.Increment(ref _misses);
                RecordTelemetry(misses: 1);
                return;
            }

            CacheMetadata? metadata;
            try
            {
                await using var metadataStream = File.OpenRead(paths.Metadata);
                metadata = await JsonSerializer.DeserializeAsync<CacheMetadata>(metadataStream);
            }
            catch (Exception ex) when (ex is IOException or JsonException or UnauthorizedAccessException)
            {
                _memoryCache.Remove(key);
                DeleteEntry(paths);
                Interlocked.Increment(ref _misses);
                Interlocked.Increment(ref _invalidEntries);
                RecordTelemetry(misses: 1, invalid: 1);
                _ = TryRemoveIndexAsync(key);
                return;
            }
            if (metadata is null || metadata.Url != args.Request.Uri) return;

            // Cache hits must not read/hash the entire asset before serving it.
            // Full content validation remains available through the manual health check.
            if (metadata.Length <= 0 || new FileInfo(paths.Body).Length != metadata.Length)
            {
                _memoryCache.Remove(key);
                DeleteEntry(paths);
                Interlocked.Increment(ref _invalidEntries);
                Interlocked.Increment(ref _misses);
                RecordTelemetry(misses: 1, invalid: 1);
                _ = TryRemoveIndexAsync(key);
                return;
            }

            var range = CacheByteRange.Parse(HeaderOrEmpty(args.Request.Headers, "Range"), metadata.Length);
            if (range.Kind == CacheRangeKind.Bypass) return;
            var bodyStream = new FileStream(paths.Body, FileMode.Open, FileAccess.Read,
                FileShare.ReadWrite | FileShare.Delete, 64 * 1024, FileOptions.Asynchronous | FileOptions.SequentialScan);
            Stream stream = bodyStream;
            var memoryResponse = false;
            try
            {
                // Retain a disk handle for timestamp/identity tracking; RAM avoids body reads.
                if (range.Kind == CacheRangeKind.Full && !IsMedia(metadata.Url))
                {
                    if (_memoryCache.TryGet(key, metadata.Sha256, out var cached))
                    {
                        stream = new MemoryStream(cached, writable: false);
                        memoryResponse = true;
                    }
                    else if (_memoryCache.AdmissionEpoch(metadata.Length) is { } epoch)
                    {
                        var bytes = new byte[(int)metadata.Length];
                        await bodyStream.ReadExactlyAsync(bytes);
                        bodyStream.Position = 0;
                        if (memoryGeneration == Interlocked.Read(ref _generation))
                        {
                            _memoryCache.Add(key, metadata.Sha256, bytes, epoch);
                            stream = new MemoryStream(bytes, writable: false);
                            memoryResponse = true;
                        }
                    }
                }
                // WinUI's synthetic responses can bypass CDP Fetch response interception.
                // Correct only the outgoing full module; keep disk/RAM originals intact.
                var correctedInputBoundary = false;
                if (range.Kind == CacheRangeKind.Full && GameInputBoundaryService.IsTargetResponse(sender, metadata.Url))
                {
                    using var reader = new StreamReader(stream, Encoding.UTF8, detectEncodingFromByteOrderMarks: true, leaveOpen: true);
                    var source = await reader.ReadToEndAsync();
                    stream.Position = 0;
                    if (GameInputBoundaryService.TryRewrite(source, out var corrected))
                    {
                        stream.Dispose();
                        stream = new MemoryStream(Encoding.UTF8.GetBytes(corrected), writable: false);
                        memoryResponse = true;
                        correctedInputBoundary = true;
                    }
                }
                stream = new CacheSliceStream(stream, range.Start, correctedInputBoundary ? stream.Length : range.Length);
                var headers = BuildResponseHeaders(metadata, stream.Length) + "Accept-Ranges: bytes\r\n";
                if (correctedInputBoundary)
                    headers = headers.Replace("public, max-age=31536000, immutable", "no-store", StringComparison.Ordinal) +
                        GameInputBoundaryService.ResponseHeader + ": 1\r\n";
                var status = 200;
                if (range.Kind == CacheRangeKind.Partial)
                {
                    status = 206;
                    headers += $"Content-Range: bytes {range.Start}-{range.Start + range.Length - 1}/{metadata.Length}\r\n";
                }
                else if (range.Kind == CacheRangeKind.Unsatisfiable)
                {
                    status = 416;
                    headers += $"Content-Range: bytes */{metadata.Length}\r\n";
                }
                args.Response = sender.Environment.CreateWebResourceResponse(stream.AsRandomAccessStream(), status,
                    status == 206 ? "Partial Content" : status == 416 ? "Range Not Satisfiable" : "OK", headers);
            }
            catch { stream.Dispose(); bodyStream.Dispose(); throw; }
            registration.Served.AddOrUpdate(key, 1, static (_, count) => count + 1);
            Interlocked.Increment(ref _hits);
            ObservePageResource(registration, metadata.Url, metadata.Length);
            if (registration.Active) ObserveDependencySource(metadata.Url, metadata.Length);
            if (joinedCapture) Interlocked.Increment(ref _foregroundMerged);
            RecordTelemetry(hits: 1, bytesServed: stream.Length, key: key);
            try
            {
                // Update last-use without requiring write access on the response stream.
                File.SetLastWriteTimeUtc(paths.Body, DateTime.UtcNow);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
            finally { if (memoryResponse) bodyStream.Dispose(); }
        }
        catch (Exception ex)
        {
            AppServices.Debug($"Managed cache read failed: {ex.Message}");
        }
        finally { deferral.Complete(); }
    }

    private async void OnWebResourceResponseReceived(CoreWebView2 sender,
        CoreWebView2WebResourceResponseReceivedEventArgs args)
    {
        if (!IsSafeRequest(args.Request, allowRange: true) || HasConditionalRequest(args.Request))
        {
            if (GbfResourceCachePolicy.IsCacheableUrl(args.Request.Uri))
                ReportBypassOnce("request-method-or-sensitive-header");
            return;
        }
        var registration = GetRegistration(sender);
        if (registration is null) return;
        var key = CacheKey(args.Request.Uri);
        if (ConsumeServed(registration, key)) return;
        // The original immutable asset can be reused, but the response-specific
        // compatibility edit must never replace it in the persistent sidecar cache.
        if (HeaderOrEmpty(args.Response.Headers, GbfResourceCachePolicy.TransientResponseHeader) == "1") return;
        if (HasHeader(args.Response.Headers, "Set-Cookie"))
        {
            ReportBypassOnce("response-status-or-set-cookie");
            return;
        }

        var length = ReadContentLength(args.Response.Headers);
        if (IsMedia(args.Request.Uri) && (args.Response.StatusCode == 206 ||
            args.Response.StatusCode == 200 && (length is > MaximumEntrySize ||
                !string.IsNullOrEmpty(HeaderOrEmpty(args.Request.Headers, "Range")))))
        {
            QueueMediaCompletion(args.Request.Uri);
            return;
        }
        if (args.Response.StatusCode != 200 || !IsSafeRequest(args.Request)) return;
        if (length is > MaximumEntrySize) return;
        var paths = PathsFor(key);
        var refreshing = registration.RefreshUntil > DateTimeOffset.UtcNow;
        if (!refreshing && File.Exists(paths.Body) && File.Exists(paths.Metadata)) return;
        var availability = CheckWriteAvailability();
        if (!availability.CanWrite)
        {
            RecordTelemetry(lowSpace: 1);
            return;
        }
        var generation = Interlocked.Read(ref _generation);
        var sharedGeneration = ReadCacheGeneration();

        try
        {
            var content = await args.Response.GetContentAsync();
            if (content is null)
            {
                ReportBypassOnce("response-content-unavailable");
                if (IsMedia(args.Request.Uri)) QueueMediaCompletion(args.Request.Uri);
                return;
            }
            Directory.CreateDirectory(paths.Directory);
            var temporary = paths.Body + "." + Guid.NewGuid().ToString("N") + ".tmp";
            CopyResult copied;
            CacheMetadata metadata;
            try
            {
                copied = await Task.Run(async () =>
                {
                    await using var output = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write,
                        FileShare.None, 64 * 1024, FileOptions.Asynchronous | FileOptions.SequentialScan);
                    return await CopyWithLimitAsync(content.AsStreamForRead(), output, MaximumEntrySize);
                });
                var contentType = HeaderOrEmpty(args.Response.Headers, "Content-Type");
                if (!GbfResourceContentValidator.IsValid(args.Request.Uri, contentType,
                        copied.Prefix, copied.Length))
                    throw new InvalidDataException("Resource content did not match its declared file type.");

                metadata = new CacheMetadata(
                    args.Request.Uri,
                    contentType,
                    HeaderOrEmpty(args.Response.Headers, "Access-Control-Allow-Origin"),
                    HeaderOrEmpty(args.Response.Headers, "Access-Control-Expose-Headers"),
                    copied.Length,
                    copied.Sha256,
                    DateTimeOffset.UtcNow);
                await _maintenanceGate.WaitAsync();
                try
                {
                    await using var directoryLock = await AcquireDirectoryLockAsync().ConfigureAwait(false);
                    if (generation != Interlocked.Read(ref _generation) ||
                        !sharedGeneration.Equals(ReadCacheGeneration(), StringComparison.Ordinal)) return;
                    File.Move(temporary, paths.Body, overwrite: true);
                    await WriteMetadataAtomicallyAsync(paths.Metadata, metadata);
                    _validatedFiles[key] = new ValidatedFile(copied.Length,
                        File.GetLastWriteTimeUtc(paths.Body).Ticks, copied.Sha256);
                    // Keep the index commit inside the same cross-process lock as the files,
                    // so a version cleanup cannot be followed by a stale index write.
                    try
                    {
                        await _index.UpsertAsync(ToIndexEntry(key, paths, metadata, DateTimeOffset.UtcNow)).ConfigureAwait(false);
                    }
                    catch (Exception ex) { AppServices.Debug($"Managed cache index write failed: {ex.Message}"); }
                    Interlocked.Exchange(ref _dashboardDirty, 1);
                    CompleteCapture(key);
                    ObservePageResource(registration, metadata.Url, metadata.Length);
                    if (registration.Active) ObserveDependencySource(metadata.Url, metadata.Length);
                }
                finally { _maintenanceGate.Release(); }
            }
            finally
            {
                try { if (File.Exists(temporary)) File.Delete(temporary); }
                catch (IOException) { }
            }
            Interlocked.Increment(ref _writes);
            Interlocked.Add(ref _bytesStored, copied.Length);
            RecordTelemetry(writes: 1, bytesWritten: copied.Length);
        }
        catch (IOException ex)
        {
            InvalidateDiskAvailability();
            if (!CheckWriteAvailability().CanWrite) RecordTelemetry(lowSpace: 1);
            AppServices.Log($"Managed cache write failed: {ex.GetType().Name}; {ex.Message}");
        }
        catch (Exception ex)
        {
            AppServices.Log($"Managed cache write failed: {ex.GetType().Name}; {ex.Message}");
        }
    }

    private void ReportBypassOnce(string reason)
    {
        if (_reportedBypassReasons.TryAdd(reason, 0))
            AppServices.Log($"Managed cache capture bypassed: {reason}.");
    }

    private static bool IsSafeRequest(CoreWebView2WebResourceRequest request, bool allowRange = false) =>
        request.Method.Equals("GET", StringComparison.OrdinalIgnoreCase) &&
        GbfResourceCachePolicy.IsCacheableUrl(request.Uri) &&
        (allowRange || string.IsNullOrEmpty(HeaderOrEmpty(request.Headers, "Range"))) &&
        string.IsNullOrEmpty(HeaderOrEmpty(request.Headers, "Authorization")) &&
        string.IsNullOrEmpty(HeaderOrEmpty(request.Headers, "Cookie"));

    private static bool HasConditionalRequest(CoreWebView2WebResourceRequest request) =>
        new[] { "If-Range", "If-Match", "If-None-Match", "If-Modified-Since", "If-Unmodified-Since" }
            .Any(name => !string.IsNullOrEmpty(HeaderOrEmpty(request.Headers, name)));

    private static async Task<CopyResult> CopyWithLimitAsync(Stream input, Stream output, long limit)
    {
        var buffer = new byte[64 * 1024];
        var prefix = new byte[512];
        var prefixLength = 0;
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        long total = 0;
        while (true)
        {
            var read = await input.ReadAsync(buffer);
            if (read == 0) return new CopyResult(total, Convert.ToHexString(hash.GetHashAndReset()),
                prefix[..prefixLength]);
            total += read;
            if (total > limit) throw new InvalidDataException("Resource exceeds the managed cache entry limit.");
            hash.AppendData(buffer, 0, read);
            if (prefixLength < prefix.Length)
            {
                var take = Math.Min(read, prefix.Length - prefixLength);
                buffer.AsSpan(0, take).CopyTo(prefix.AsSpan(prefixLength));
                prefixLength += take;
            }
            await output.WriteAsync(buffer.AsMemory(0, read));
        }
    }

    private async Task<bool> ValidateEntryAsync(CachePaths paths, CacheMetadata metadata,
        CancellationToken cancellationToken)
    {
        if (!File.Exists(paths.Body) || metadata.Length <= 0 || metadata.Sha256 is not { Length: 64 }) return false;
        var info = new FileInfo(paths.Body);
        if (info.Length != metadata.Length) return false;
        var key = Path.GetFileNameWithoutExtension(paths.Body);
        var stamp = new ValidatedFile(info.Length, info.LastWriteTimeUtc.Ticks, metadata.Sha256);
        if (_validatedFiles.TryGetValue(key, out var validated) && validated == stamp) return true;

        await using var stream = new FileStream(paths.Body, FileMode.Open, FileAccess.Read,
            FileShare.ReadWrite | FileShare.Delete, 64 * 1024, FileOptions.Asynchronous | FileOptions.SequentialScan);
        var prefix = new byte[(int)Math.Min(512L, info.Length)];
        await stream.ReadExactlyAsync(prefix, cancellationToken);
        if (!GbfResourceContentValidator.IsValid(metadata.Url, metadata.ContentType, prefix, info.Length)) return false;
        stream.Position = 0;
        var hash = Convert.ToHexString(await SHA256.HashDataAsync(stream, cancellationToken));
        if (!hash.Equals(metadata.Sha256, StringComparison.OrdinalIgnoreCase)) return false;
        _validatedFiles[key] = stamp;
        return true;
    }

    private async Task RunTelemetryLoopAsync()
    {
        using var timer = new PeriodicTimer(TimeSpan.FromSeconds(1));
        try
        {
            while (await timer.WaitForNextTickAsync().ConfigureAwait(false))
                await FlushAsync().ConfigureAwait(false);
        }
        catch (Exception ex) { AppServices.Debug($"Managed cache telemetry loop stopped: {ex.Message}"); }
    }

    private void RecordTelemetry(long hits = 0, long misses = 0, long writes = 0,
        long bytesWritten = 0, long bytesServed = 0, long invalid = 0, long lowSpace = 0,
        string? key = null)
    {
        bool flush;
        lock (_telemetryLock)
        {
            _pendingHits += hits;
            _pendingMisses += misses;
            _pendingWrites += writes;
            _pendingBytesWritten += bytesWritten;
            _pendingBytesServed += bytesServed;
            _pendingInvalidEntries += invalid;
            _pendingLowSpaceEvents += lowSpace;
            _pendingEventCount += hits + misses + writes + invalid + lowSpace;
            if (key is not null && hits > 0)
            {
                var now = DateTimeOffset.UtcNow;
                _pendingEntryHits[key] = _pendingEntryHits.TryGetValue(key, out var existing)
                    ? new EntryHitDelta(existing.Count + hits, now)
                    : new EntryHitDelta(hits, now);
            }
            flush = _pendingEventCount >= 128;
        }
        if (flush) _ = FlushAsync();
    }

    private void Requeue(CacheTelemetryDelta delta)
    {
        lock (_telemetryLock)
        {
            _pendingHits += delta.Hits;
            _pendingMisses += delta.Misses;
            _pendingWrites += delta.Writes;
            _pendingBytesWritten += delta.BytesWritten;
            _pendingBytesServed += delta.BytesServed;
            _pendingInvalidEntries += delta.InvalidEntries;
            _pendingLowSpaceEvents += delta.LowSpaceEvents;
            _pendingEventCount += delta.Hits + delta.Misses + delta.Writes + delta.InvalidEntries + delta.LowSpaceEvents;
            foreach (var hit in delta.EntryHits)
                _pendingEntryHits[hit.Key] = _pendingEntryHits.TryGetValue(hit.Key, out var existing)
                    ? new EntryHitDelta(existing.Count + hit.Value.Count,
                        existing.LastAccessUtc > hit.Value.LastAccessUtc ? existing.LastAccessUtc : hit.Value.LastAccessUtc)
                    : hit.Value;
        }
    }

    private CacheIndexEntry ToIndexEntry(string key, CachePaths paths, CacheMetadata metadata,
        DateTimeOffset verifiedAt)
    {
        var descriptor = GbfResourceCachePolicy.Describe(metadata.Url, metadata.ContentType);
        var lastAccess = metadata.StoredAt;
        try { lastAccess = new DateTimeOffset(File.GetLastWriteTimeUtc(paths.Body)); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        return new CacheIndexEntry(key, metadata.Url, Path.GetRelativePath(_root, paths.Body),
            metadata.ContentType, descriptor.Category, descriptor.Version, metadata.Length, metadata.Sha256,
            metadata.StoredAt, lastAccess, verifiedAt);
    }

    private async Task TryRemoveIndexAsync(string key)
    {
        try { await _index.RemoveAsync(key).ConfigureAwait(false); }
        catch (Exception ex) { AppServices.Debug($"Managed cache stale index cleanup failed: {ex.Message}"); }
    }

    private DriveSpaceSnapshot ReadDriveSpace()
    {
        Directory.CreateDirectory(_root);
        var fullPath = Path.GetFullPath(_root);
        var root = Path.GetPathRoot(fullPath) ?? throw new IOException("Cache drive could not be resolved.");
        var drive = new DriveInfo(root);
        return new DriveSpaceSnapshot(drive.AvailableFreeSpace, drive.TotalSize);
    }

    private void InvalidateDiskAvailability()
    {
        lock (_diskSpaceLock) _availabilityExpires = DateTimeOffset.MinValue;
    }

    private async Task<FileStream> AcquireDirectoryLockAsync(CancellationToken cancellationToken = default)
    {
        Directory.CreateDirectory(_root);
        var lockPath = Path.Combine(_root, ".cache-write.lock");
        var deadline = DateTimeOffset.UtcNow.AddSeconds(30);
        while (true)
        {
            cancellationToken.ThrowIfCancellationRequested();
            try
            {
                return new FileStream(lockPath, FileMode.OpenOrCreate, FileAccess.ReadWrite,
                    FileShare.None, 1, FileOptions.Asynchronous);
            }
            catch (IOException) when (DateTimeOffset.UtcNow < deadline)
            {
                await Task.Delay(50, cancellationToken).ConfigureAwait(false);
            }
        }
    }

    private string ReadCacheGeneration()
    {
        try
        {
            var path = Path.Combine(_root, ".cache-generation");
            return File.Exists(path) ? File.ReadAllText(path) : string.Empty;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return string.Empty; }
    }

    private void WriteCacheGeneration()
    {
        var path = Path.Combine(_root, ".cache-generation");
        var temporary = path + ".tmp";
        try
        {
            File.WriteAllText(temporary, Guid.NewGuid().ToString("N"));
            File.Move(temporary, path, overwrite: true);
        }
        finally
        {
            try { if (File.Exists(temporary)) File.Delete(temporary); }
            catch (IOException) { }
        }
    }

    private static async Task WriteMetadataAtomicallyAsync(string path, CacheMetadata metadata)
    {
        var temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            await using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write,
                             FileShare.None, 16 * 1024, FileOptions.Asynchronous))
                await JsonSerializer.SerializeAsync(stream, metadata);
            File.Move(temporary, path, overwrite: true);
        }
        finally
        {
            try { if (File.Exists(temporary)) File.Delete(temporary); }
            catch (IOException) { }
        }
    }

    private static string BuildResponseHeaders(CacheMetadata metadata, long length)
    {
        var builder = new StringBuilder();
        AddHeader(builder, "Content-Type", metadata.ContentType);
        AddHeader(builder, "Access-Control-Allow-Origin", metadata.AllowOrigin);
        AddHeader(builder, "Access-Control-Expose-Headers", metadata.ExposeHeaders);
        AddHeader(builder, "Content-Length", length.ToString(System.Globalization.CultureInfo.InvariantCulture));
        AddHeader(builder, "Cache-Control", "public, max-age=31536000, immutable");
        AddHeader(builder, "X-Grancypher-Cache", "HIT");
        return builder.ToString();
    }

    private static void AddHeader(StringBuilder builder, string name, string value)
    {
        if (string.IsNullOrWhiteSpace(value) || value.Contains('\r') || value.Contains('\n')) return;
        builder.Append(name).Append(": ").Append(value).Append("\r\n");
    }

    private static bool HasHeader(CoreWebView2HttpResponseHeaders headers, string name) =>
        !string.IsNullOrEmpty(HeaderOrEmpty(headers, name));

    private static long? ReadContentLength(CoreWebView2HttpResponseHeaders headers) =>
        long.TryParse(HeaderOrEmpty(headers, "Content-Length"), out var length) && length >= 0 ? length : null;

    private static string HeaderOrEmpty(CoreWebView2HttpRequestHeaders headers, string name)
    {
        try { return headers.GetHeader(name); }
        catch (COMException) { return string.Empty; }
        catch (ArgumentException) { return string.Empty; }
    }

    private static string HeaderOrEmpty(CoreWebView2HttpResponseHeaders headers, string name)
    {
        try { return headers.GetHeader(name); }
        catch (COMException) { return string.Empty; }
        catch (ArgumentException) { return string.Empty; }
    }

    private static string CacheKey(string address) =>
        Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(address))).ToLowerInvariant();

    private CachePaths PathsFor(string key)
    {
        var directory = Path.Combine(_root, key[..2]);
        var basePath = Path.Combine(directory, key);
        return new CachePaths(directory, basePath + ".body", basePath + ".json");
    }

    private static void DeleteEntry(CachePaths paths)
    {
        try { if (File.Exists(paths.Body)) File.Delete(paths.Body); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        try { if (File.Exists(paths.Metadata)) File.Delete(paths.Metadata); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
    }

    private Registration? GetRegistration(CoreWebView2 webView) =>
        _registrations.TryGetValue(webView, out var registration) ? registration : null;

    private static bool ConsumeServed(Registration registration, string key)
    {
        while (registration.Served.TryGetValue(key, out var count))
        {
            if (count <= 1) return registration.Served.TryRemove(key, out _);
            if (registration.Served.TryUpdate(key, count - 1, count)) return true;
        }
        return false;
    }

    private sealed class Registration
    {
        public DateTimeOffset RefreshUntil { get; set; }
        public volatile string PageCategory = "none";
        public volatile bool Active = true;
        public ConcurrentDictionary<string, int> Served { get; } = new();
    }

    private sealed record CacheMetadata(string Url, string ContentType, string AllowOrigin,
        string ExposeHeaders, long Length, string Sha256, DateTimeOffset StoredAt);
    private sealed record CachePaths(string Directory, string Body, string Metadata);
    private sealed record CopyResult(long Length, string Sha256, byte[] Prefix);
    private sealed record ValidatedFile(long Length, long LastWriteTicks, string Sha256);
}

public sealed record ResourceCacheStatistics(long Hits, long Misses, long Writes, long BytesWritten,
    long InvalidEntries);
public sealed record ResourceCacheHealthReport(int CheckedEntries, int RemovedEntries, long RemovedBytes);
internal sealed record DriveSpaceSnapshot(long AvailableBytes, long TotalBytes);
public sealed record ResourceCacheWriteAvailability(bool CanWrite, long AvailableBytes, long TotalBytes,
    long MinimumFreeBytes, bool MeasurementAvailable);
public sealed record ResourceCacheDashboard(ResourceCacheStatistics Session, CacheCumulativeStatistics Cumulative,
    long FileCount, long TotalBytes, IReadOnlyList<CacheUsageGroup> Categories,
    IReadOnlyList<CacheUsageGroup> Versions, ResourceCacheWriteAvailability WriteAvailability,
    CacheHealthSnapshot? LastHealthCheck);
