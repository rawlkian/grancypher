namespace GranblueBrowser.Services;

/// <summary>Byte-bounded SLRU. Only immutable, already verified small resources enter this cache.</summary>
internal sealed class GbfResourceMemoryCache
{
    internal const int MaximumItemBytes = 1024 * 1024;
    private readonly object _gate = new();
    private readonly Dictionary<string, Entry> _entries = new(StringComparer.Ordinal);
    private readonly LinkedList<string> _probation = new(), _protected = new();
    private long _bytes, _protectedBytes, _hits, _limit;
    private bool _enabled;
    private long _epoch;
    public bool IsEnabled { get { lock (_gate) return _enabled; } }
    public bool Contains(string key, string sha)
    {
        lock (_gate) return _enabled && _entries.TryGetValue(key, out var entry) && entry.Sha.Equals(sha, StringComparison.OrdinalIgnoreCase);
    }

    public void Configure(bool enabled, int limitMiB)
    {
        lock (_gate)
        {
            var limit = (limitMiB is 32 or 64 or 128 ? limitMiB : 64) * 1024L * 1024;
            if (_enabled == enabled && _limit == limit) return;
            _enabled = enabled;
            _limit = limit;
            _epoch++;
            ClearEntries();
        }
    }
    public long? AdmissionEpoch(long length)
    {
        lock (_gate) return _enabled && length > 0 && length <= MaximumItemBytes ? _epoch : null;
    }
    public bool TryGet(string key, string sha, out byte[] bytes)
    {
        lock (_gate)
        {
            bytes = [];
            if (!_enabled || !_entries.TryGetValue(key, out var entry)) return false;
            if (!entry.Sha.Equals(sha, StringComparison.OrdinalIgnoreCase)) { Remove(key); return false; }
            if (entry.Protected) _protected.Remove(entry.Node);
            else { _probation.Remove(entry.Node); entry.Protected = true; _protectedBytes += entry.Bytes.Length; }
            _protected.AddFirst(entry.Node);
            while (_protectedBytes > _limit * 3 / 4 && _protected.Last is { } last)
            {
                var demoted = _entries[last.Value];
                _protected.Remove(last);
                demoted.Protected = false;
                _protectedBytes -= demoted.Bytes.Length;
                _probation.AddFirst(last);
            }
            _hits++;
            bytes = entry.Bytes;
            return true;
        }
    }
    public void Add(string key, string sha, byte[] bytes, long epoch)
    {
        lock (_gate)
        {
            if (!_enabled || epoch != _epoch || bytes.Length == 0 || bytes.Length > MaximumItemBytes) return;
            Remove(key);
            while (_bytes + bytes.Length > _limit)
            {
                var victim = _probation.Last ?? _protected.Last;
                if (victim is null) break;
                Remove(victim.Value);
            }
            var node = _probation.AddFirst(key);
            _entries[key] = new Entry(bytes, sha, node);
            _bytes += bytes.Length;
        }
    }
    public void Remove(string key)
    {
        lock (_gate)
        {
            if (!_entries.Remove(key, out var entry)) return;
            if (entry.Protected) { _protected.Remove(entry.Node); _protectedBytes -= entry.Bytes.Length; }
            else _probation.Remove(entry.Node);
            _bytes -= entry.Bytes.Length;
        }
    }
    public void Clear() { lock (_gate) { _epoch++; ClearEntries(); } }
    private void ClearEntries() { _entries.Clear(); _probation.Clear(); _protected.Clear(); _bytes = _protectedBytes = 0; }
    public ResourceMemoryCacheStatistics GetStatistics()
    {
        lock (_gate) return new(_enabled, _bytes, _limit, _entries.Count, _hits);
    }
    private sealed class Entry(byte[] bytes, string sha, LinkedListNode<string> node)
    {
        public byte[] Bytes { get; } = bytes;
        public string Sha { get; } = sha;
        public LinkedListNode<string> Node { get; } = node;
        public bool Protected { get; set; }
    }
}

public sealed record ResourceMemoryCacheStatistics(bool Enabled, long Bytes, long LimitBytes, int Entries, long Hits);
