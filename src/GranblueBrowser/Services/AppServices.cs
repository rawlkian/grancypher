using System.Diagnostics;

namespace GranblueBrowser.Services;

public static class AppServices
{
    public static string DefaultDataDirectory { get; } = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "GranblueBrowser");

    private static readonly string LocationFile = Path.Combine(DefaultDataDirectory, "data-directory.txt");
    private static string _currentDataDirectory = ReadSavedLocation();

    public static string CurrentDataDirectory => _currentDataDirectory;
    public static bool IsFirstRun { get; private set; }
    public static string? DataMigrationError { get; private set; }
    public static SettingsService Settings { get; private set; } = new(DefaultDataDirectory);
    public static BrowserEnvironmentService BrowserEnvironment { get; private set; } = new(DefaultDataDirectory, Settings);
    public static ExtensionService Extensions { get; } = new();

    public static async Task InitializeAsync()
    {
        Directory.CreateDirectory(DefaultDataDirectory);
        _currentDataDirectory = ReadSavedLocation();
        Directory.CreateDirectory(_currentDataDirectory);
        var settingsExists = File.Exists(Path.Combine(_currentDataDirectory, "settings.json"));
        var welcomePending = Path.Combine(_currentDataDirectory, "welcome-pending.flag");
        IsFirstRun = !settingsExists || File.Exists(welcomePending);
        if (!settingsExists) File.WriteAllText(welcomePending, "pending");
        Settings = new SettingsService(_currentDataDirectory);
        await Settings.LoadAsync();
        BrowserEnvironment = new BrowserEnvironmentService(_currentDataDirectory, Settings);

        try
        {
            var desired = string.IsNullOrWhiteSpace(Settings.Current.ProgramDataDirectory)
                ? DefaultDataDirectory : Settings.Current.ProgramDataDirectory;
            if (!Path.GetFullPath(desired).Equals(_currentDataDirectory, StringComparison.OrdinalIgnoreCase))
                await ChangeDataDirectoryAsync(desired);
        }
        catch (Exception ex)
        {
            DataMigrationError = ex.Message;
            Log($"Program data migration deferred: {ex}");
        }
    }

    public static void MarkWelcomeComplete()
    {
        var marker = Path.Combine(_currentDataDirectory, "welcome-pending.flag");
        if (File.Exists(marker)) File.Delete(marker);
        IsFirstRun = false;
    }

    private static string ReadSavedLocation()
    {
        try
        {
            if (File.Exists(LocationFile))
            {
                var value = File.ReadAllText(LocationFile).Trim();
                if (Path.IsPathFullyQualified(value)) return Path.GetFullPath(value);
            }
        }
        catch { /* Fall back to the default data directory. */ }
        return DefaultDataDirectory;
    }

    public static string ValidateDataDirectory(string directory)
    {
        if (!Path.IsPathFullyQualified(directory))
            throw new ArgumentException("程序数据目录必须是绝对路径。");
        var full = Path.GetFullPath(directory).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        if (full.Length <= (Path.GetPathRoot(full)?.Length ?? 0) || full.StartsWith(@"\\", StringComparison.Ordinal))
            throw new ArgumentException("请选择本机磁盘上的普通文件夹，不能直接使用磁盘根目录或网络目录。");
        if (!Directory.Exists(Path.GetDirectoryName(full)))
            throw new ArgumentException("程序数据目录的上级文件夹不存在。");
        var current = _currentDataDirectory.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        if (!full.Equals(current, StringComparison.OrdinalIgnoreCase) &&
            (full.StartsWith(current + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase) ||
             current.StartsWith(full + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)))
            throw new ArgumentException("新目录不能位于当前数据目录内部，也不能包含当前目录。");
        return full;
    }

    public static async Task ChangeDataDirectoryAsync(string directory)
    {
        var target = ValidateDataDirectory(directory);
        if (target.Equals(_currentDataDirectory, StringComparison.OrdinalIgnoreCase)) return;
        if (HasOtherGrancypherInstance() && Directory.Exists(Path.Combine(_currentDataDirectory, "WebView2")))
            throw new InvalidOperationException("迁移前请关闭其他 Grancypher 窗口，再重新启动。当前数据仍保留在原目录。");
        if (Directory.Exists(target) && Directory.EnumerateFileSystemEntries(target).Any() &&
            !File.Exists(Path.Combine(target, "settings.json")))
            throw new IOException("目标目录已有其他文件。请选择空目录，或由 Grancypher 创建的旧数据目录。");

        var source = _currentDataDirectory;
        var stage = target + ".migrating-" + Guid.NewGuid().ToString("N");
        await Task.Run(() => CopyDirectory(source, stage));

        string? backup = null;
        if (Directory.Exists(target))
        {
            if (Directory.EnumerateFileSystemEntries(target).Any() && !File.Exists(Path.Combine(target, "settings.json")))
                throw new IOException("目标目录在迁移期间被其他程序写入，已停止迁移且保留原始资料。");
            backup = target + ".backup-" + DateTime.Now.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N")[..6];
            Directory.Move(target, backup);
        }
        try { Directory.Move(stage, target); }
        catch
        {
            if (backup is not null && !Directory.Exists(target)) Directory.Move(backup, target);
            throw;
        }

        _currentDataDirectory = target;
        Settings = new SettingsService(target);
        await Settings.LoadAsync();
        BrowserEnvironment = new BrowserEnvironmentService(target, Settings);
        Directory.CreateDirectory(DefaultDataDirectory);
        File.WriteAllText(LocationFile, target);
        DataMigrationError = null;
        Log($"Program data moved to {target}; source and any replaced target were retained as backups.");
    }

    private static void CopyDirectory(string source, string destination)
    {
        Directory.CreateDirectory(destination);
        foreach (var entry in Directory.EnumerateFileSystemEntries(source))
        {
            var target = Path.Combine(destination, Path.GetFileName(entry));
            var attributes = File.GetAttributes(entry);
            if ((attributes & FileAttributes.ReparsePoint) != 0)
                throw new IOException($"数据目录包含链接，无法安全迁移：{entry}");
            if ((attributes & FileAttributes.Directory) != 0) CopyDirectory(entry, target);
            else File.Copy(entry, target);
        }
    }

    private static bool HasOtherGrancypherInstance()
    {
        var processes = Process.GetProcessesByName("Grancypher");
        try { return processes.Any(process => process.Id != Environment.ProcessId); }
        finally { foreach (var process in processes) process.Dispose(); }
    }

    public static void Log(string message)
    {
        try
        {
            var logDirectory = Path.Combine(_currentDataDirectory, "Logs");
            Directory.CreateDirectory(logDirectory);
            var line = $"{DateTimeOffset.Now:O} {message}{Environment.NewLine}";
            File.AppendAllText(Path.Combine(logDirectory, $"app-{DateTime.Now:yyyyMMdd}.log"), line);
        }
        catch { /* Logging must never take the application down. */ }
    }
}
