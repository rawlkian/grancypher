using System.Globalization;

namespace GranblueBrowser.Services;

internal enum CacheRangeKind { Full, Partial, Unsatisfiable, Bypass }
internal readonly record struct CacheByteRange(CacheRangeKind Kind, long Start, long Length)
{
    public static CacheByteRange Parse(string? header, long total)
    {
        if (string.IsNullOrEmpty(header)) return new(CacheRangeKind.Full, 0, total);
        if (total <= 0 || header.Length > 128 || !header.StartsWith("bytes=", StringComparison.OrdinalIgnoreCase))
            return new(CacheRangeKind.Bypass, 0, 0);
        var value = header[6..].Trim();
        var dash = value.IndexOf('-');
        if (dash < 0 || value.Contains(',') || value[(dash + 1)..].Contains('-')) return new(CacheRangeKind.Bypass, 0, 0);
        static bool Number(string s, out long n) => long.TryParse(s, NumberStyles.None, CultureInfo.InvariantCulture, out n);
        if (dash == 0)
        {
            if (!Number(value[1..], out var suffix)) return new(CacheRangeKind.Bypass, 0, 0);
            if (suffix == 0) return new(CacheRangeKind.Unsatisfiable, 0, 0);
            var size = Math.Min(suffix, total);
            return new(CacheRangeKind.Partial, total - size, size);
        }
        if (!Number(value[..dash], out var start)) return new(CacheRangeKind.Bypass, 0, 0);
        var last = total - 1;
        if (dash != value.Length - 1 && (!Number(value[(dash + 1)..], out last) || last < start))
            return new(CacheRangeKind.Bypass, 0, 0);
        if (start >= total) return new(CacheRangeKind.Unsatisfiable, 0, 0);
        return new(CacheRangeKind.Partial, start, Math.Min(last, total - 1) - start + 1);
    }
}

/// <summary>A seekable view of a file; WinRT reads cannot escape the selected byte interval.</summary>
internal sealed class CacheSliceStream : Stream
{
    private readonly Stream _source;
    private readonly long _offset, _length;
    public CacheSliceStream(Stream source, long offset, long length)
    {
        if (!source.CanSeek || offset < 0 || length < 0 || offset > source.Length || length > source.Length - offset)
            throw new ArgumentOutOfRangeException(nameof(length));
        (_source, _offset, _length) = (source, offset, length);
        _source.Position = offset;
    }
    public override bool CanRead => _source.CanRead;
    public override bool CanSeek => _source.CanSeek;
    public override bool CanWrite => false;
    public override long Length => _length;
    public override long Position { get => _source.Position - _offset; set => Seek(value, SeekOrigin.Begin); }
    private int Limit(int count) => (int)Math.Min(count, Math.Max(0, _length - Position));
    public override int Read(byte[] buffer, int offset, int count) => _source.Read(buffer, offset, Limit(count));
    public override int Read(Span<byte> buffer) => _source.Read(buffer[..Limit(buffer.Length)]);
    public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default) =>
        _source.ReadAsync(buffer[..Limit(buffer.Length)], cancellationToken);
    public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken cancellationToken) =>
        _source.ReadAsync(buffer, offset, Limit(count), cancellationToken);
    public override long Seek(long offset, SeekOrigin origin)
    {
        var position = origin switch
        {
            SeekOrigin.Begin => offset, SeekOrigin.Current => checked(Position + offset),
            SeekOrigin.End => checked(_length + offset), _ => throw new ArgumentOutOfRangeException(nameof(origin))
        };
        if (position < 0 || position > _length) throw new IOException("Seek outside cached byte range.");
        _source.Position = checked(_offset + position);
        return position;
    }
    public override void Flush() { }
    public override void SetLength(long value) => throw new NotSupportedException();
    public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
    protected override void Dispose(bool disposing) { if (disposing) _source.Dispose(); base.Dispose(disposing); }
    public override async ValueTask DisposeAsync() { await _source.DisposeAsync(); GC.SuppressFinalize(this); }
}
