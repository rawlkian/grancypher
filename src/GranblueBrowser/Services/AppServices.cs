namespace GranblueBrowser.Services;

public static class AppServices
{
    public static UpdateService Updates { get; } = new();
    private static FileStream? _profileLease;
    public static ProfileService Profiles { get; } = new(AppContext.BaseDirectory);
    public static string ProfileName { get; } = ReadProfileName();
    public static string? ProfileSelectionError { get; private set; }
    private static string SettingsFileName => "settings.json";
    public static string ConfigurationDirectory => Profiles.ProfileDirectory(ProfileName);
    public static string DefaultDataDirectory { get; } = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Grancypher");
    public static string DefaultCacheDirectory { get; } = Path.Combine(DefaultDataDirectory, "Cache");
    public static string DefaultCookiesDirectory => Path.Combine(ConfigurationDirectory, "WebView2");
    public static bool DebugEnabled => DebugLogService.IsEnabled(ConfigurationDirectory);
    public static string DebugLogPath => DebugLogService.FilePath(ConfigurationDirectory);

    public static string CurrentCacheDirectory { get; private set; } = DefaultCacheDirectory;
    public static string CurrentCookiesDirectory { get; private set; } = DefaultCookiesDirectory;
    public static string CurrentDataDirectory => CurrentCookiesDirectory;
    public static bool IsFirstRun { get; private set; }
    public static string? DataMigrationError { get; private set; }
    private static string? _legacyDataDirectory;
    public static SettingsService Settings { get; private set; } = CreateSettingsService();
    public static BrowserEnvironmentService BrowserEnvironment { get; private set; } =
        new(DefaultCookiesDirectory, DefaultCacheDirectory, Settings);
    public static GbfResourceCacheService ResourceCache { get; private set; } =
        new(DefaultCacheDirectory);
    public static ExtensionService Extensions { get; } = new();
    public static BrowserAudioService BrowserAudio { get; } = new();

    public static async Task InitializeAsync()
    {
        Profiles.MigrateLegacyProfile(ProfileName);
        try
        {
            ProfileRelocationCompleted = Profiles.TryCompletePendingRelocation(ProfileName);
            CacheCopyCompleted = Profiles.TryCompletePendingCacheCopy(ProfileName);
        }
        catch (IOException ex) { DataMigrationError = ex.Message; Log($"Profile relocation delayed: {ex}"); }
        Directory.CreateDirectory(ConfigurationDirectory);
        var settingsPath = Path.Combine(ConfigurationDirectory, SettingsFileName);
        var welcomePending = Path.Combine(ConfigurationDirectory, $"welcome-pending.{ProfileName}.flag");
        var settingsExist = File.Exists(settingsPath);
        var migrated = !settingsExist && ProfileName == "Default" && TryMigrateLegacySettings(settingsPath);
        IsFirstRun = (!settingsExist && !migrated) || File.Exists(welcomePending);
        if (!settingsExist && !migrated) File.WriteAllText(welcomePending, "pending");

        Settings = CreateSettingsService();
        await Settings.LoadAsync();
        MigrateLegacyStorageSetting(Settings.Current);
        try
        {
            Profiles.EnsureCoLocatedCookies(ProfileName,
                ResolveStorageDirectory(Settings.Current.CookiesDirectory, DefaultCookiesDirectory));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidOperationException)
        {
            DataMigrationError = ex.Message;
            Log($"Cookies co-location delayed: {ex}");
        }
        _profileLease ??= Profiles.AcquireLease(ProfileName);
        if (Profiles.UsesCoLocatedCookies(ProfileName))
            Settings.Current.CookiesDirectory = DefaultCookiesDirectory;
        CurrentCacheDirectory = ResolveStorageDirectory(Settings.Current.CacheDirectory, DefaultCacheDirectory);
        CurrentCookiesDirectory = ResolveStorageDirectory(Settings.Current.CookiesDirectory, DefaultCookiesDirectory);
        Directory.CreateDirectory(CurrentCacheDirectory);
        Directory.CreateDirectory(CurrentCookiesDirectory);
        BrowserEnvironment = new BrowserEnvironmentService(CurrentCookiesDirectory, CurrentCacheDirectory, Settings);
        ResourceCache = new GbfResourceCacheService(CurrentCacheDirectory);
        ResourceCache.ConfigureMemoryCache(Settings.Current.LocalCacheEnabled && Settings.Current.MemoryCacheEnabled,
            Settings.Current.MemoryCacheLimitMiB);
        ResourceCache.SetBackgroundDownloadsPaused(Settings.Current.BackgroundCacheDownloadsPaused);
        ResourceCache.ConfigurePagePrefetch(Settings.Current.LocalCacheEnabled && Settings.Current.PagePrefetchEnabled);
        ResourceCache.ConfigureDependencyPrefetch(Settings.Current.LocalCacheEnabled && Settings.Current.DependencyPrefetchEnabled);
        if (!IsFirstRun) await Settings.SaveAsync();
    }

    public static bool CacheCopyCompleted { get; private set; }
    public static bool ProfileRelocationCompleted { get; private set; }

    private static SettingsService CreateSettingsService()
    {
        var settings = new SettingsService(ConfigurationDirectory, SettingsFileName);
        settings.Current.RuntimeLogEnabled = RuntimeLogService.ReadEnabled(Profiles.SettingsPath(ProfileName));
        return settings;
    }

    private static string ReadProfileName()
    {
        try { return Profiles.ResolveStartupProfile(Environment.GetCommandLineArgs().Skip(1)); }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException)
        {
            ProfileSelectionError = ex.Message;
            return Profiles.StartupProfileName;
        }
    }

    private static bool TryMigrateLegacySettings(string destination)
    {
        try
        {
            var locationFile = Path.Combine(DefaultDataDirectory, "data-directory.txt");
            var legacyDirectory = DefaultDataDirectory;
            if (File.Exists(locationFile))
            {
                var saved = File.ReadAllText(locationFile).Trim();
                if (Path.IsPathFullyQualified(saved)) legacyDirectory = Path.GetFullPath(saved);
            }
            var source = Path.Combine(legacyDirectory, "settings.json");
            if (!File.Exists(source)) return false;
            File.Copy(source, destination, overwrite: false);
            _legacyDataDirectory = legacyDirectory;
            return true;
        }
        catch (Exception ex) { DataMigrationError = ex.Message; return false; }
    }

    private static void MigrateLegacyStorageSetting(Models.AppSettings settings)
    {
#pragma warning disable CS0618
        if (!string.IsNullOrWhiteSpace(settings.ProgramDataDirectory))
        {
            var oldRoot = settings.ProgramDataDirectory;
            if (string.IsNullOrWhiteSpace(settings.CookiesDirectory))
                settings.CookiesDirectory = Path.Combine(oldRoot, "WebView2");
            if (string.IsNullOrWhiteSpace(settings.CacheDirectory))
                settings.CacheDirectory = Path.Combine(oldRoot, "Cache");
            settings.ProgramDataDirectory = string.Empty;
        }
        else if (_legacyDataDirectory is not null && string.IsNullOrWhiteSpace(settings.CookiesDirectory))
        {
            settings.CookiesDirectory = Path.Combine(_legacyDataDirectory, "WebView2");
        }
#pragma warning restore CS0618
    }

    private static string ResolveStorageDirectory(string configured, string fallback) =>
        string.IsNullOrWhiteSpace(configured) ? fallback : ValidateStorageDirectory(configured);

    public static string ValidateStorageDirectory(string directory)
    {
        if (!Path.IsPathFullyQualified(directory))
            throw new ArgumentException("保存目录必须是绝对路径。");
        var full = Path.GetFullPath(directory).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        if (full.Length <= (Path.GetPathRoot(full)?.Length ?? 0) || full.StartsWith(@"\\", StringComparison.Ordinal))
            throw new ArgumentException("请选择本机磁盘上的普通文件夹，不能直接使用磁盘根目录或网络目录。");
        var parent = Path.GetDirectoryName(full);
        if (string.IsNullOrEmpty(parent) || !Directory.Exists(parent))
            throw new ArgumentException("保存目录的上级文件夹不存在。");
        return full;
    }

    public static string ValidateDataDirectory(string directory) => ValidateStorageDirectory(directory);

    public static Task ChangeDataDirectoryAsync(string directory)
    {
        Settings.Current.CookiesDirectory = ValidateStorageDirectory(directory);
        return Settings.SaveAsync();
    }

    public static void MarkWelcomeComplete()
    {
        var marker = Path.Combine(ConfigurationDirectory, $"welcome-pending.{ProfileName}.flag");
        if (File.Exists(marker)) File.Delete(marker);
        IsFirstRun = false;
    }

    public static void Log(string message)
    {
        try
        {
            RuntimeLogService.Write(ConfigurationDirectory, Settings.Current.RuntimeLogEnabled, message);
        }
        catch { }
        Debug(message);
    }

    public static void Debug(string message)
    {
        try { DebugLogService.Write(ConfigurationDirectory, message); }
        catch { /* Diagnostics must never prevent the browser from running. */ }
    }
}
