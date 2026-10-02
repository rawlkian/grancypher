using System.Collections.Concurrent;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

public sealed partial class GbfResourceCacheService
{
    private volatile bool _backgroundPaused;
    private long _foregroundUntil, _foregroundMerged, _backgroundMerged, _backgroundBytes;
    private int _backgroundActive;
    private readonly ConcurrentDictionary<CoreWebView2, long> _foregroundLoads = new();
    private readonly ConcurrentDictionary<string, TaskCompletionSource<bool>> _captureFlights = new(StringComparer.Ordinal);
    private readonly Dictionary<string, DateTimeOffset> _mediaRetryAfter = new(StringComparer.Ordinal);

    public void SetBackgroundDownloadsPaused(bool paused) => _backgroundPaused = paused;
    private bool ForegroundBusy => DateTimeOffset.UtcNow.ToUnixTimeMilliseconds() < Interlocked.Read(ref _foregroundUntil) ||
        _foregroundLoads.Values.Any(until => until > DateTimeOffset.UtcNow.ToUnixTimeMilliseconds());
    internal void NoteForegroundRequest() => Interlocked.Exchange(ref _foregroundUntil,
        DateTimeOffset.UtcNow.AddMilliseconds(750).ToUnixTimeMilliseconds());
    private void NoteNavigation(CoreWebView2 view, bool starting)
    {
        if (starting) _foregroundLoads[view] = DateTimeOffset.UtcNow.AddSeconds(15).ToUnixTimeMilliseconds();
        else _foregroundLoads.TryRemove(view, out _);
        NoteForegroundRequest();
    }
    private async Task<bool> WaitForBackgroundTurnAsync(CancellationToken token, Func<bool>? current = null)
    {
        while (_backgroundPaused || ForegroundBusy || PageSafetyBlocked)
        {
            if (current is not null && !current()) return false;
            await Task.Delay(100, token).ConfigureAwait(false);
        }
        return current is null || current();
    }
    public ResourceCacheDownloadStatistics GetDownloadStatistics()
    {
        lock (_mediaLock)
        {
            var now = DateTimeOffset.UtcNow;
            foreach (var key in _mediaRetryAfter.Where(x => x.Value <= now).Select(x => x.Key).ToArray()) _mediaRetryAfter.Remove(key);
            return new(_backgroundPaused, ForegroundBusy, _mediaPending.Count, Volatile.Read(ref _backgroundActive),
                Interlocked.Read(ref _backgroundBytes), Interlocked.Read(ref _foregroundMerged),
                Interlocked.Read(ref _backgroundMerged), _mediaRetryAfter.Count);
        }
    }
    private void DeferMediaRetry(string key, TimeSpan delay)
    {
        lock (_mediaLock)
        {
            if (_mediaRetryAfter.Count >= 512)
                _mediaRetryAfter.Remove(_mediaRetryAfter.MinBy(x => x.Value).Key);
            _mediaRetryAfter[key] = DateTimeOffset.UtcNow.Add(delay);
        }
    }

    /// <summary>Only a short wait for another WebView's ordinary capture, never an extra network request.</summary>
    internal async Task<bool> JoinCaptureAsync(string key)
    {
        if (_captureFlights.Count >= 256) return false;
        var candidate = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        var flight = _captureFlights.GetOrAdd(key, candidate);
        if (ReferenceEquals(flight, candidate))
        {
            _ = ExpireCaptureAsync(key, candidate);
            return false;
        }
        try { return await flight.Task.WaitAsync(TimeSpan.FromMilliseconds(500)).ConfigureAwait(false); }
        catch (TimeoutException) { return false; }
    }
    private async Task ExpireCaptureAsync(string key, TaskCompletionSource<bool> flight)
    {
        await Task.Delay(3000).ConfigureAwait(false);
        if (_captureFlights.TryRemove(new KeyValuePair<string, TaskCompletionSource<bool>>(key, flight))) flight.TrySetResult(false);
    }
    internal void CompleteCapture(string key)
    {
        if (_captureFlights.TryRemove(key, out var flight)) flight.TrySetResult(true);
    }
    private void CancelCaptureFlights()
    {
        foreach (var key in _captureFlights.Keys)
            if (_captureFlights.TryRemove(key, out var flight)) flight.TrySetResult(false);
    }
}

public sealed record ResourceCacheDownloadStatistics(bool ManuallyPaused, bool ForegroundBusy,
    int Pending, int Active, long DownloadedBytes, long ForegroundMerged, long BackgroundMerged, int DeferredResources);
