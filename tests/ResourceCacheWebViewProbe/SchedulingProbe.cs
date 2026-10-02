using GranblueBrowser.Services;
using System.Net;
using System.Net.Http.Headers;

internal static class SchedulingProbe
{
    private const string Asset = "https://prd-game-a-granbluefantasy.akamaized.net/assets/1790670663/audio/scheduler.mp3";
    public static async Task RunAsync(string root)
    {
        var calls = 0;
        using var client = new HttpClient(new Handler(() => { Interlocked.Increment(ref calls); return Response(new SlowStream(512 * 1024)); }));
        var cache = Service(Path.Combine(root, "scheduler-pause"), client);
        cache.SetBackgroundDownloadsPaused(true);
        cache.QueueMediaCompletion(Asset);
        await Task.Delay(250);
        if (calls != 0 || cache.GetDownloadStatistics() is not { ManuallyPaused: true, Pending: 1 })
            throw new Exception("Paused scheduler started a network request.");
        cache.NoteForegroundRequest();
        cache.SetBackgroundDownloadsPaused(false);
        await Task.Delay(250);
        if (calls != 0 || !cache.GetDownloadStatistics().ForegroundBusy)
            throw new Exception("Background request did not yield to foreground.");
        await Until(() => cache.GetDownloadStatistics().DownloadedBytes > 0);
        cache.SetBackgroundDownloadsPaused(true);
        var before = cache.GetDownloadStatistics().DownloadedBytes;
        await Task.Delay(250);
        if (cache.GetDownloadStatistics().DownloadedBytes - before > 64 * 1024)
            throw new Exception("Active download kept reading while paused.");
        cache.SetBackgroundDownloadsPaused(false);
        await Until(() => cache.PendingMediaDownloads == 0);
        if (cache.GetStatistics().Writes != 1) throw new Exception("Resume did not commit complete content.");
        Console.WriteLine("PASS: queued pause, foreground yield, active-stream pause and resume.");

        var release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var sharedCalls = 0;
        using var sharedClient = new HttpClient(new Handler(() =>
        {
            Interlocked.Increment(ref sharedCalls);
            started.TrySetResult();
            return Response(new SlowStream(128 * 1024, release.Task));
        }));
        var sharedRoot = Path.Combine(root, "scheduler-shared");
        var first = Service(sharedRoot, sharedClient);
        var second = Service(sharedRoot, sharedClient);
        first.QueueMediaCompletion(Asset);
        first.QueueMediaCompletion(Asset);
        await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
        second.QueueMediaCompletion(Asset);
        await Task.Delay(250);
        if (sharedCalls != 1) throw new Exception("Shared cache launched duplicate network completion.");
        release.TrySetResult();
        await Until(() => first.PendingMediaDownloads == 0 && second.PendingMediaDownloads == 0);
        if (sharedCalls != 1 || first.GetStatistics().Writes + second.GetStatistics().Writes != 1 ||
            first.GetDownloadStatistics().BackgroundMerged != 1)
            throw new Exception("Shared resource lease or merge count failed.");
        Console.WriteLine("PASS: two cache instances share one media download; duplicate triggers merge.");

        var failedCalls = 0;
        using var failedClient = new HttpClient(new Handler(() => { failedCalls++; return new HttpResponseMessage(HttpStatusCode.NotFound); }));
        var failures = Service(Path.Combine(root, "scheduler-failures"), failedClient);
        failures.QueueMediaCompletion(Asset);
        await Until(() => failures.PendingMediaDownloads == 0);
        failures.QueueMediaCompletion(Asset);
        await Task.Delay(100);
        if (failedCalls != 1 || failures.GetDownloadStatistics().DeferredResources != 1)
            throw new Exception("Dead resource was retried during cooldown.");
        Console.WriteLine("PASS: 404 cooldown suppresses repeated background requests.");

        if (await cache.JoinCaptureAsync("fixture-key")) throw new Exception("First capture must not wait for itself.");
        var follower = cache.JoinCaptureAsync("fixture-key");
        cache.CompleteCapture("fixture-key");
        if (!await follower) throw new Exception("Capture follower did not reuse completion signal.");
        await cache.JoinCaptureAsync("slow-fixture");
        var clock = System.Diagnostics.Stopwatch.StartNew();
        if (await cache.JoinCaptureAsync("slow-fixture") || clock.Elapsed > TimeSpan.FromSeconds(2))
            throw new Exception("Capture timeout did not fall back promptly.");
        Console.WriteLine("PASS: ordinary capture completion joins and bounded timeout falls back.");
    }
    private static GbfResourceCacheService Service(string directory, HttpClient client) =>
        new(directory, () => new DriveSpaceSnapshot(20L << 30, 40L << 30), client);
    private static async Task Until(Func<bool> done)
    {
        var end = DateTimeOffset.UtcNow.AddSeconds(15);
        while (!done() && DateTimeOffset.UtcNow < end) await Task.Delay(25);
        if (!done()) throw new TimeoutException("Scheduler fixture did not complete.");
    }
    private static HttpResponseMessage Response(Stream stream)
    {
        var response = new HttpResponseMessage(HttpStatusCode.OK) { Content = new StreamContent(stream) };
        response.Content.Headers.ContentLength = stream.Length;
        response.Content.Headers.ContentType = new MediaTypeHeaderValue("audio/mpeg");
        return response;
    }
    private sealed class Handler(Func<HttpResponseMessage> response) : HttpMessageHandler
    {
        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken) => Task.FromResult(response());
    }
    private sealed class SlowStream(long size, Task? start = null) : Stream
    {
        private long _position;
        public override bool CanRead => true;
        public override bool CanSeek => false;
        public override bool CanWrite => false;
        public override long Length => size;
        public override long Position { get => _position; set => throw new NotSupportedException(); }
        public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
        {
            if (start is not null) await start.WaitAsync(cancellationToken);
            await Task.Delay(30, cancellationToken);
            var count = (int)Math.Min(buffer.Length, size - _position);
            buffer.Span[..count].Clear();
            if (_position == 0 && count >= 3) "ID3"u8.CopyTo(buffer.Span);
            _position += count;
            return count;
        }
        public override int Read(byte[] buffer, int offset, int count) => throw new NotSupportedException();
        public override void Flush() { }
        public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
        public override void SetLength(long value) => throw new NotSupportedException();
        public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
    }
}
