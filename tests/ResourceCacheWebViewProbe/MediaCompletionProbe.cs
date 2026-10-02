using GranblueBrowser.Services;
using System.Net;
using System.Net.Http.Headers;

internal static class MediaCompletionProbe
{
    public static async Task RunAsync(string root)
    {
        const string url = "https://prd-game-a-granbluefantasy.akamaized.net/assets/1790670663/audio/probe.mp3";
        var directory = Path.Combine(root, "media-stream");
        var calls = 0;
        using var client = new HttpClient(new FixtureHandler(request =>
        {
            calls++;
            if (request.Headers.Contains("Cookie") || request.Headers.Contains("Authorization") || request.Headers.Contains("Range"))
                throw new Exception("Sensitive header on background completion.");
            return Response(124L * 1024 * 1024);
        }));
        var cache = new GbfResourceCacheService(directory, () => new DriveSpaceSnapshot(20L << 30, 40L << 30), client);
        cache.QueueMediaCompletion(url);
        cache.QueueMediaCompletion(url);
        await Complete(cache);
        var stats = cache.GetStatistics();
        if (calls != 1 || stats.Writes != 1 || stats.BytesWritten != 124L * 1024 * 1024)
            throw new Exception("Large media completion/deduplication failed: " + stats);
        cache.QueueMediaCompletion(url);
        await Complete(cache);
        if (calls != 1) throw new Exception("Existing media was downloaded again.");
        if ((await cache.CheckHealthAsync()).RemovedEntries != 0) throw new Exception("Large media hash check failed.");
        Console.WriteLine("PASS: 124 MiB media streamed with bounded buffer, full SHA-256, no credentials, deduplicated and reused.");
        foreach (var mode in new[] { "partial", "cookie", "redirect", "encoded", "truncated", "low-space", "clear-during-write" })
        {
            var testDirectory = Path.Combine(root, "media-" + mode);
            var spaceCalls = 0;
            GbfResourceCacheService? service = null;
            using var fixtureClient = new HttpClient(new FixtureHandler(request =>
            {
                var response = Response(8);
                if (mode == "partial") response.StatusCode = HttpStatusCode.PartialContent;
                if (mode == "cookie") response.Headers.TryAddWithoutValidation("Set-Cookie", "private=value");
                if (mode == "redirect") response.StatusCode = HttpStatusCode.Redirect;
                if (mode == "encoded") response.Content.Headers.ContentEncoding.Add("gzip");
                if (mode == "truncated") response.Content.Headers.ContentLength = 16;
                if (mode == "clear-during-write")
                    response.Content = new StreamContent(new GeneratedStream(8, () => service!.ClearAsync().GetAwaiter().GetResult()));
                return response;
            }));
            service = new GbfResourceCacheService(testDirectory,
                () => new DriveSpaceSnapshot(mode == "low-space" && ++spaceCalls > 1 ? GbfResourceCacheService.MinimumFreeSpace - 1 : 20L << 30, 40L << 30), fixtureClient);
            service.QueueMediaCompletion(url);
            await Complete(service);
            var managed = Path.Combine(testDirectory, "ManagedResources");
            if (service.GetStatistics().Writes != 0 || Directory.Exists(managed) &&
                Directory.EnumerateFiles(managed, "*", SearchOption.AllDirectories).Any(p => p.EndsWith(".body") || p.EndsWith(".tmp")))
                throw new Exception("Unsafe or incomplete media was committed: " + mode);
            Console.WriteLine("PASS: background media rejects " + mode + " and removes temporary files.");
        }
        // Remove only the large generated fixture bodies, not the diagnostic profile or user cache.
        var fixtureRoot = Path.GetFullPath(Path.Combine(directory, "ManagedResources"));
        if (!fixtureRoot.StartsWith(Path.GetFullPath(root) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
            throw new Exception("Unexpected fixture cleanup path.");
        foreach (var path in Directory.EnumerateFiles(fixtureRoot, "*.body", SearchOption.AllDirectories)) File.Delete(path);
    }
    private static async Task Complete(GbfResourceCacheService cache)
    {
        var deadline = DateTimeOffset.UtcNow.AddSeconds(45);
        while (cache.PendingMediaDownloads > 0 && DateTimeOffset.UtcNow < deadline) await Task.Delay(50);
        if (cache.PendingMediaDownloads != 0) throw new TimeoutException("Media fixture download did not complete.");
    }
    private static HttpResponseMessage Response(long size)
    {
        var response = new HttpResponseMessage(HttpStatusCode.OK) { Content = new StreamContent(new GeneratedStream(size)) };
        response.Content.Headers.ContentLength = size;
        response.Content.Headers.ContentType = new MediaTypeHeaderValue("audio/mpeg");
        return response;
    }
    private sealed class FixtureHandler(Func<HttpRequestMessage, HttpResponseMessage> respond) : HttpMessageHandler
    {
        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken) => Task.FromResult(respond(request));
    }
    private sealed class GeneratedStream(long size, Action? onFirstRead = null) : Stream
    {
        private long _position;
        public override bool CanRead => true;
        public override bool CanSeek => false;
        public override bool CanWrite => false;
        public override long Length => size;
        public override long Position { get => _position; set => throw new NotSupportedException(); }
        public override int Read(byte[] buffer, int offset, int count)
        {
            if (_position == 0) onFirstRead?.Invoke();
            var read = (int)Math.Min(count, size - _position);
            buffer.AsSpan(offset, read).Clear();
            if (_position == 0 && read >= 3) "ID3"u8.CopyTo(buffer.AsSpan(offset));
            _position += read;
            return read;
        }
        public override void Flush() { }
        public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
        public override void SetLength(long value) => throw new NotSupportedException();
        public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
    }
}
