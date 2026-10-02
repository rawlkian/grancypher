using Microsoft.Data.Sqlite;

namespace GranblueBrowser.Services;

/// <summary>A disposable catalogue for the sidecar cache. The body and JSON files remain authoritative.</summary>
internal sealed partial class GbfResourceCacheIndex
{
    private readonly string _databasePath;
    private readonly string _connectionString;
    private readonly SemaphoreSlim _initializationGate = new(1, 1);
    private volatile bool _initialized;

    public GbfResourceCacheIndex(string root)
    {
        _databasePath = Path.Combine(root, "cache-index.db");
        _connectionString = new SqliteConnectionStringBuilder
        {
            DataSource = _databasePath,
            Mode = SqliteOpenMode.ReadWriteCreate,
            Cache = SqliteCacheMode.Shared,
            Pooling = true,
            DefaultTimeout = 5
        }.ToString();
    }

    public async Task InitializeAsync(CancellationToken cancellationToken = default)
    {
        if (_initialized) return;
        await _initializationGate.WaitAsync(cancellationToken).ConfigureAwait(false);
        try
        {
            if (_initialized) return;
            Directory.CreateDirectory(Path.GetDirectoryName(_databasePath)!);
            try { await CreateSchemaAsync(cancellationToken).ConfigureAwait(false); }
            catch (SqliteException)
            {
                SqliteConnection.ClearAllPools();
                BackupCorruptDatabase();
                await CreateSchemaAsync(cancellationToken).ConfigureAwait(false);
            }
            _initialized = true;
        }
        finally { _initializationGate.Release(); }
    }

    public async Task UpsertAsync(CacheIndexEntry entry, CancellationToken cancellationToken = default)
    {
        await InitializeAsync(cancellationToken).ConfigureAwait(false);
        await using var connection = await OpenAsync(cancellationToken).ConfigureAwait(false);
        await UpsertAsync(connection, null, entry, cancellationToken).ConfigureAwait(false);
    }

    public async Task ReconcileAsync(IReadOnlyCollection<CacheIndexEntry> entries,
        CancellationToken cancellationToken = default)
    {
        await InitializeAsync(cancellationToken).ConfigureAwait(false);
        await using var connection = await OpenAsync(cancellationToken).ConfigureAwait(false);
        await using var transaction = connection.BeginTransaction();
        await ExecuteAsync(connection, transaction,
            "CREATE TEMP TABLE IF NOT EXISTS seen_cache_keys(cache_key TEXT PRIMARY KEY); DELETE FROM seen_cache_keys;",
            cancellationToken).ConfigureAwait(false);
        foreach (var entry in entries)
        {
            await UpsertAsync(connection, transaction, entry, cancellationToken).ConfigureAwait(false);
            await using var seen = connection.CreateCommand();
            seen.Transaction = transaction;
            seen.CommandText = "INSERT OR IGNORE INTO seen_cache_keys(cache_key) VALUES ($key);";
            seen.Parameters.AddWithValue("$key", entry.Key);
            await seen.ExecuteNonQueryAsync(cancellationToken).ConfigureAwait(false);
        }
        await ExecuteAsync(connection, transaction,
            "DELETE FROM cache_entries WHERE cache_key NOT IN (SELECT cache_key FROM seen_cache_keys);",
            cancellationToken).ConfigureAwait(false);
        await transaction.CommitAsync(cancellationToken).ConfigureAwait(false);
    }

    public async Task RemoveAsync(string key, CancellationToken cancellationToken = default)
    {
        await InitializeAsync(cancellationToken).ConfigureAwait(false);
        await using var connection = await OpenAsync(cancellationToken).ConfigureAwait(false);
        await using var command = connection.CreateCommand();
        command.CommandText = "DELETE FROM cache_entries WHERE cache_key=$key; DELETE FROM page_resources WHERE cache_key=$key;";
        command.Parameters.AddWithValue("$key", key);
        await command.ExecuteNonQueryAsync(cancellationToken).ConfigureAwait(false);
    }

    public async Task ApplyTelemetryAsync(CacheTelemetryDelta delta,
        CancellationToken cancellationToken = default)
    {
        if (delta.IsEmpty) return;
        await InitializeAsync(cancellationToken).ConfigureAwait(false);
        await using var connection = await OpenAsync(cancellationToken).ConfigureAwait(false);
        await using var transaction = connection.BeginTransaction();
        await using (var command = connection.CreateCommand())
        {
            command.Transaction = transaction;
            command.CommandText = """
                UPDATE cache_counters SET
                  hits=hits+$hits, misses=misses+$misses, writes=writes+$writes,
                  bytes_written=bytes_written+$written, bytes_served=bytes_served+$served,
                  invalid_entries=invalid_entries+$invalid, low_space_events=low_space_events+$low
                WHERE id=1;
                """;
            command.Parameters.AddWithValue("$hits", delta.Hits);
            command.Parameters.AddWithValue("$misses", delta.Misses);
            command.Parameters.AddWithValue("$writes", delta.Writes);
            command.Parameters.AddWithValue("$written", delta.BytesWritten);
            command.Parameters.AddWithValue("$served", delta.BytesServed);
            command.Parameters.AddWithValue("$invalid", delta.InvalidEntries);
            command.Parameters.AddWithValue("$low", delta.LowSpaceEvents);
            await command.ExecuteNonQueryAsync(cancellationToken).ConfigureAwait(false);
        }
        foreach (var hit in delta.EntryHits)
        {
            await using var command = connection.CreateCommand();
            command.Transaction = transaction;
            command.CommandText = """
                UPDATE cache_entries SET hit_count=hit_count+$count, last_access_utc=$access
                WHERE cache_key=$key;
                """;
            command.Parameters.AddWithValue("$count", hit.Value.Count);
            command.Parameters.AddWithValue("$access", hit.Value.LastAccessUtc.ToUnixTimeMilliseconds());
            command.Parameters.AddWithValue("$key", hit.Key);
            await command.ExecuteNonQueryAsync(cancellationToken).ConfigureAwait(false);
        }
        await transaction.CommitAsync(cancellationToken).ConfigureAwait(false);
    }

    public async Task RecordHealthAsync(ResourceCacheHealthReport report,
        CancellationToken cancellationToken = default)
    {
        await InitializeAsync(cancellationToken).ConfigureAwait(false);
        await using var connection = await OpenAsync(cancellationToken).ConfigureAwait(false);
        await using var command = connection.CreateCommand();
        command.CommandText = """
            UPDATE cache_health SET checked_utc=$utc, checked_entries=$checked,
              removed_entries=$removed, removed_bytes=$bytes WHERE id=1;
            """;
        command.Parameters.AddWithValue("$utc", DateTimeOffset.UtcNow.ToUnixTimeMilliseconds());
        command.Parameters.AddWithValue("$checked", report.CheckedEntries);
        command.Parameters.AddWithValue("$removed", report.RemovedEntries);
        command.Parameters.AddWithValue("$bytes", report.RemovedBytes);
        await command.ExecuteNonQueryAsync(cancellationToken).ConfigureAwait(false);
    }

    public async Task<CacheIndexSnapshot> GetSnapshotAsync(CancellationToken cancellationToken = default)
    {
        await InitializeAsync(cancellationToken).ConfigureAwait(false);
        await using var connection = await OpenAsync(cancellationToken).ConfigureAwait(false);
        var counters = await ReadCountersAsync(connection, cancellationToken).ConfigureAwait(false);
        long count;
        long bytes;
        await using (var command = connection.CreateCommand())
        {
            command.CommandText = "SELECT COUNT(*), COALESCE(SUM(byte_length),0) FROM cache_entries;";
            await using var reader = await command.ExecuteReaderAsync(cancellationToken).ConfigureAwait(false);
            await reader.ReadAsync(cancellationToken).ConfigureAwait(false);
            count = reader.GetInt64(0);
            bytes = reader.GetInt64(1);
        }
        var categories = await ReadGroupsAsync(connection,
            "SELECT category, COUNT(*), SUM(byte_length) FROM cache_entries GROUP BY category ORDER BY SUM(byte_length) DESC;",
            cancellationToken).ConfigureAwait(false);
        var versions = await ReadGroupsAsync(connection,
            "SELECT asset_version, COUNT(*), SUM(byte_length) FROM cache_entries GROUP BY asset_version ORDER BY SUM(byte_length) DESC;",
            cancellationToken).ConfigureAwait(false);
        CacheHealthSnapshot? health = null;
        await using (var command = connection.CreateCommand())
        {
            command.CommandText = "SELECT checked_utc, checked_entries, removed_entries, removed_bytes FROM cache_health WHERE id=1;";
            await using var reader = await command.ExecuteReaderAsync(cancellationToken).ConfigureAwait(false);
            if (await reader.ReadAsync(cancellationToken).ConfigureAwait(false) && !reader.IsDBNull(0))
                health = new CacheHealthSnapshot(DateTimeOffset.FromUnixTimeMilliseconds(reader.GetInt64(0)),
                    reader.GetInt64(1), reader.GetInt64(2), reader.GetInt64(3));
        }
        return new CacheIndexSnapshot(count, bytes, counters, categories, versions, health);
    }

    public async Task<CacheCumulativeStatistics> GetCountersAsync(CancellationToken cancellationToken = default)
    {
        await InitializeAsync(cancellationToken).ConfigureAwait(false);
        await using var connection = await OpenAsync(cancellationToken).ConfigureAwait(false);
        return await ReadCountersAsync(connection, cancellationToken).ConfigureAwait(false);
    }

    public async Task ClearAsync(CancellationToken cancellationToken = default)
    {
        await InitializeAsync(cancellationToken).ConfigureAwait(false);
        await using var connection = await OpenAsync(cancellationToken).ConfigureAwait(false);
        await using var transaction = connection.BeginTransaction();
        await ExecuteAsync(connection, transaction, """
            DELETE FROM cache_entries;
            DELETE FROM page_resources;
            DELETE FROM page_transitions;
            UPDATE cache_counters SET hits=0, misses=0, writes=0, bytes_written=0,
              bytes_served=0, invalid_entries=0, low_space_events=0 WHERE id=1;
            UPDATE cache_health SET checked_utc=NULL, checked_entries=0, removed_entries=0, removed_bytes=0 WHERE id=1;
            """, cancellationToken).ConfigureAwait(false);
        await transaction.CommitAsync(cancellationToken).ConfigureAwait(false);
    }

    private async Task CreateSchemaAsync(CancellationToken cancellationToken)
    {
        await using var connection = await OpenAsync(cancellationToken).ConfigureAwait(false);
        await ExecuteAsync(connection, null, """
            PRAGMA journal_mode=WAL;
            PRAGMA synchronous=NORMAL;
            PRAGMA busy_timeout=5000;
            CREATE TABLE IF NOT EXISTS cache_entries(
              cache_key TEXT PRIMARY KEY, url TEXT NOT NULL UNIQUE, relative_body_path TEXT NOT NULL,
              content_type TEXT NOT NULL, category TEXT NOT NULL, asset_version TEXT NOT NULL,
              byte_length INTEGER NOT NULL, sha256 TEXT NOT NULL, stored_utc INTEGER NOT NULL,
              last_access_utc INTEGER NOT NULL, last_verified_utc INTEGER NOT NULL, hit_count INTEGER NOT NULL DEFAULT 0);
            CREATE INDEX IF NOT EXISTS ix_cache_entries_category ON cache_entries(category);
            CREATE INDEX IF NOT EXISTS ix_cache_entries_version ON cache_entries(asset_version);
            CREATE TABLE IF NOT EXISTS cache_counters(
              id INTEGER PRIMARY KEY CHECK(id=1), hits INTEGER NOT NULL DEFAULT 0,
              misses INTEGER NOT NULL DEFAULT 0, writes INTEGER NOT NULL DEFAULT 0,
              bytes_written INTEGER NOT NULL DEFAULT 0, bytes_served INTEGER NOT NULL DEFAULT 0,
              invalid_entries INTEGER NOT NULL DEFAULT 0, low_space_events INTEGER NOT NULL DEFAULT 0);
            INSERT OR IGNORE INTO cache_counters(id) VALUES(1);
            CREATE TABLE IF NOT EXISTS cache_health(
              id INTEGER PRIMARY KEY CHECK(id=1), checked_utc INTEGER NULL,
              checked_entries INTEGER NOT NULL DEFAULT 0, removed_entries INTEGER NOT NULL DEFAULT 0,
              removed_bytes INTEGER NOT NULL DEFAULT 0);
            INSERT OR IGNORE INTO cache_health(id) VALUES(1);
            CREATE TABLE IF NOT EXISTS page_resources(
              page TEXT NOT NULL,cache_key TEXT NOT NULL,url TEXT NOT NULL,byte_length INTEGER NOT NULL,
              last_seen INTEGER NOT NULL,PRIMARY KEY(page,cache_key));
            CREATE TABLE IF NOT EXISTS page_transitions(
              from_page TEXT NOT NULL,to_page TEXT NOT NULL,seen INTEGER NOT NULL,last_seen INTEGER NOT NULL,
              PRIMARY KEY(from_page,to_page));
            PRAGMA user_version=2;
            """, cancellationToken).ConfigureAwait(false);
    }

    private async Task<SqliteConnection> OpenAsync(CancellationToken cancellationToken)
    {
        var connection = new SqliteConnection(_connectionString);
        try
        {
            await connection.OpenAsync(cancellationToken).ConfigureAwait(false);
            await using var command = connection.CreateCommand();
            command.CommandText = "PRAGMA busy_timeout=5000;";
            await command.ExecuteNonQueryAsync(cancellationToken).ConfigureAwait(false);
            return connection;
        }
        catch { await connection.DisposeAsync().ConfigureAwait(false); throw; }
    }

    private static async Task UpsertAsync(SqliteConnection connection, SqliteTransaction? transaction,
        CacheIndexEntry entry, CancellationToken cancellationToken)
    {
        await using var command = connection.CreateCommand();
        command.Transaction = transaction;
        command.CommandText = """
            INSERT INTO cache_entries(cache_key,url,relative_body_path,content_type,category,asset_version,
              byte_length,sha256,stored_utc,last_access_utc,last_verified_utc,hit_count)
            VALUES($key,$url,$path,$type,$category,$version,$length,$sha,$stored,$access,$verified,0)
            ON CONFLICT(cache_key) DO UPDATE SET url=excluded.url, relative_body_path=excluded.relative_body_path,
              content_type=excluded.content_type, category=excluded.category, asset_version=excluded.asset_version,
              byte_length=excluded.byte_length, sha256=excluded.sha256, stored_utc=excluded.stored_utc,
              last_access_utc=MAX(cache_entries.last_access_utc,excluded.last_access_utc),
              last_verified_utc=excluded.last_verified_utc;
            """;
        command.Parameters.AddWithValue("$key", entry.Key);
        command.Parameters.AddWithValue("$url", entry.Url);
        command.Parameters.AddWithValue("$path", entry.RelativeBodyPath);
        command.Parameters.AddWithValue("$type", entry.ContentType);
        command.Parameters.AddWithValue("$category", entry.Category);
        command.Parameters.AddWithValue("$version", entry.AssetVersion);
        command.Parameters.AddWithValue("$length", entry.Length);
        command.Parameters.AddWithValue("$sha", entry.Sha256);
        command.Parameters.AddWithValue("$stored", entry.StoredAt.ToUnixTimeMilliseconds());
        command.Parameters.AddWithValue("$access", entry.LastAccessAt.ToUnixTimeMilliseconds());
        command.Parameters.AddWithValue("$verified", entry.LastVerifiedAt.ToUnixTimeMilliseconds());
        await command.ExecuteNonQueryAsync(cancellationToken).ConfigureAwait(false);
    }

    private static async Task<CacheCumulativeStatistics> ReadCountersAsync(SqliteConnection connection,
        CancellationToken cancellationToken)
    {
        await using var command = connection.CreateCommand();
        command.CommandText = "SELECT hits,misses,writes,bytes_written,bytes_served,invalid_entries,low_space_events FROM cache_counters WHERE id=1;";
        await using var reader = await command.ExecuteReaderAsync(cancellationToken).ConfigureAwait(false);
        await reader.ReadAsync(cancellationToken).ConfigureAwait(false);
        return new CacheCumulativeStatistics(reader.GetInt64(0), reader.GetInt64(1), reader.GetInt64(2),
            reader.GetInt64(3), reader.GetInt64(4), reader.GetInt64(5), reader.GetInt64(6));
    }

    private static async Task<IReadOnlyList<CacheUsageGroup>> ReadGroupsAsync(SqliteConnection connection,
        string sql, CancellationToken cancellationToken)
    {
        var result = new List<CacheUsageGroup>();
        await using var command = connection.CreateCommand();
        command.CommandText = sql;
        await using var reader = await command.ExecuteReaderAsync(cancellationToken).ConfigureAwait(false);
        while (await reader.ReadAsync(cancellationToken).ConfigureAwait(false))
            result.Add(new CacheUsageGroup(reader.GetString(0), reader.GetInt64(1), reader.GetInt64(2)));
        return result;
    }

    private static async Task ExecuteAsync(SqliteConnection connection, SqliteTransaction? transaction,
        string sql, CancellationToken cancellationToken)
    {
        await using var command = connection.CreateCommand();
        command.Transaction = transaction;
        command.CommandText = sql;
        await command.ExecuteNonQueryAsync(cancellationToken).ConfigureAwait(false);
    }

    private void BackupCorruptDatabase()
    {
        var stamp = DateTimeOffset.UtcNow.ToString("yyyyMMdd-HHmmssfff");
        foreach (var suffix in new[] { "", "-wal", "-shm" })
        {
            var source = _databasePath + suffix;
            if (!File.Exists(source)) continue;
            File.Move(source, _databasePath + ".corrupt-" + stamp + suffix, overwrite: false);
        }
    }
}

internal sealed record CacheIndexEntry(string Key, string Url, string RelativeBodyPath, string ContentType,
    string Category, string AssetVersion, long Length, string Sha256, DateTimeOffset StoredAt,
    DateTimeOffset LastAccessAt, DateTimeOffset LastVerifiedAt);
internal sealed record EntryHitDelta(long Count, DateTimeOffset LastAccessUtc);
internal sealed record CacheTelemetryDelta(long Hits, long Misses, long Writes, long BytesWritten,
    long BytesServed, long InvalidEntries, long LowSpaceEvents,
    IReadOnlyDictionary<string, EntryHitDelta> EntryHits)
{
    public bool IsEmpty => Hits == 0 && Misses == 0 && Writes == 0 && BytesWritten == 0 &&
                           BytesServed == 0 && InvalidEntries == 0 && LowSpaceEvents == 0 && EntryHits.Count == 0;
}
internal sealed record CacheIndexSnapshot(long FileCount, long TotalBytes, CacheCumulativeStatistics Cumulative,
    IReadOnlyList<CacheUsageGroup> Categories, IReadOnlyList<CacheUsageGroup> Versions, CacheHealthSnapshot? Health);

public sealed record CacheCumulativeStatistics(long Hits, long Misses, long Writes, long BytesWritten,
    long BytesServed, long InvalidEntries, long LowSpaceEvents);
public sealed record CacheUsageGroup(string Name, long FileCount, long Bytes);
public sealed record CacheHealthSnapshot(DateTimeOffset CheckedAt, long CheckedEntries, long RemovedEntries,
    long RemovedBytes);
