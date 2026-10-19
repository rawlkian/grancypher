using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using GranblueBrowser.Models;

namespace GranblueBrowser.Services;

public sealed class SettingsService
{
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        Converters = { new JsonStringEnumConverter() }
    };

    private readonly string _settingsPath;
    private readonly string _bookmarksPath;
    private bool _bookmarksLoadFailed;
    private readonly SemaphoreSlim _saveGate = new(1, 1);

    public SettingsService(string appDataDirectory, string fileName = "settings.json")
    {
        _settingsPath = Path.Combine(appDataDirectory, fileName);
        _bookmarksPath = Path.Combine(appDataDirectory, "bookmarks.json");
    }

    public string SettingsPath => _settingsPath;
    public string BookmarksPath => _bookmarksPath;

    public AppSettings Current { get; private set; } = new();

    public async Task LoadAsync()
    {
        var settingsExist = File.Exists(_settingsPath);
        var settingsLoaded = !settingsExist;
        var hasLegacyBookmarks = false;
        if (settingsExist) try
        {
            using var document = JsonDocument.Parse(await File.ReadAllTextAsync(_settingsPath));
            hasLegacyBookmarks = document.RootElement.ValueKind == JsonValueKind.Object &&
                document.RootElement.TryGetProperty(nameof(AppSettings.Bookmarks), out _);
            Current = document.RootElement.Deserialize<AppSettings>(JsonOptions) ?? new AppSettings();
            MigrateBrowserOptimizations(Current, document.RootElement.TryGetProperty(nameof(AppSettings.BackgroundResourceLoadingOptimizationEnabled), out _));
            Normalize(Current);
            settingsLoaded = true;
        }
        catch (Exception ex) when (ex is IOException or JsonException or UnauthorizedAccessException)
        {
            AppServices.Log($"Could not load settings, using defaults: {ex.Message}");
            Current = new AppSettings();
        }

        _bookmarksLoadFailed = false;
        if (File.Exists(_bookmarksPath))
        {
            try
            {
                await using var stream = File.OpenRead(_bookmarksPath);
                Current.Bookmarks = await JsonSerializer.DeserializeAsync<List<Bookmark>>(stream, JsonOptions)
                    ?? throw new JsonException("Bookmark file must contain an array.");
                Normalize(Current);
            }
            catch (Exception ex) when (ex is IOException or JsonException or UnauthorizedAccessException)
            {
                _bookmarksLoadFailed = true;
                AppServices.Log($"Could not load bookmarks, preserving the existing file: {ex.Message}");
            }
        }

        // Write bookmarks first so an interrupted migration never loses the old list.
        if (settingsLoaded && !_bookmarksLoadFailed &&
            (!settingsExist || hasLegacyBookmarks || !File.Exists(_bookmarksPath)))
            await SaveAsync();
    }

    public async Task SaveAsync()
    {
        await _saveGate.WaitAsync().ConfigureAwait(false);
        try
        {
            Normalize(Current);
            if (!_bookmarksLoadFailed)
                await WriteJsonAsync(_bookmarksPath, Current.Bookmarks).ConfigureAwait(false);
            await WriteJsonAsync(_settingsPath, CreateSettingsDocument(Current)).ConfigureAwait(false);
        }
        finally
        {
            _saveGate.Release();
        }
    }

    public async Task SaveBookmarksAsync()
    {
        await _saveGate.WaitAsync().ConfigureAwait(false);
        try
        {
            if (_bookmarksLoadFailed)
                throw new IOException("书签文件未能读取，无法保存更改。");
            await WriteJsonAsync(_bookmarksPath, Current.Bookmarks).ConfigureAwait(false);
        }
        finally { _saveGate.Release(); }
    }

    public void Save()
    {
        _saveGate.Wait();
        try
        {
            Normalize(Current);
            if (!_bookmarksLoadFailed) WriteJson(_bookmarksPath, Current.Bookmarks);
            WriteJson(_settingsPath, CreateSettingsDocument(Current));
        }
        finally
        {
            _saveGate.Release();
        }
    }

    private static void MigrateBrowserOptimizations(AppSettings settings, bool hasResourceSetting)
    {
        // Retain both disabled paths for profiles that opted into the old combined
        // workaround, unless the resource option was explicitly saved separately.
        // All other legacy profiles receive the new default: JS off, resources on.
        if (settings.AdditionalSettings.Remove("BackgroundCodeCacheCompatibilityEnabled", out var legacy) &&
            legacy.ValueKind == JsonValueKind.True && !hasResourceSetting)
            settings.BackgroundResourceLoadingOptimizationEnabled = false;
    }

    public static void Normalize(AppSettings settings)
    {
        settings.AdditionalSettings ??= [];
        settings.SkippedStartupUpdateVersion = Version.TryParse(settings.SkippedStartupUpdateVersion, out var skippedUpdate)
            ? skippedUpdate.ToString() : string.Empty;
        settings.PrimaryBrowserZoom = double.IsFinite(settings.PrimaryBrowserZoom)
            ? Math.Clamp(settings.PrimaryBrowserZoom, .5, 2.5) : 1;
        settings.SecondaryBrowserZoom = double.IsFinite(settings.SecondaryBrowserZoom)
            ? Math.Clamp(settings.SecondaryBrowserZoom, .5, 2.5) : 1;
        settings.QuickAccessUrl = Uri.TryCreate(settings.QuickAccessUrl, UriKind.Absolute, out var quickUri) &&
            quickUri.Scheme is "http" or "https" ? quickUri.AbsoluteUri : string.Empty;
        settings.HomeUrl = Uri.TryCreate(settings.HomeUrl, UriKind.Absolute, out _)
            ? settings.HomeUrl
            : AppSettings.DefaultHomeUrl;
        if (settings.HomeUrl == "https://game.granbluefantasy.jp/")
            settings.HomeUrl = AppSettings.DefaultHomeUrl;
        settings.WindowOpacity = Math.Clamp(settings.WindowOpacity, 0.35, 1.0);
        settings.MaterialStrength = double.IsFinite(settings.MaterialStrength)
            ? Math.Clamp(settings.MaterialStrength, 0, 1) : 1;
        if (!Enum.IsDefined(settings.Language)) settings.Language = AppLanguage.SimplifiedChinese;
        if (!Enum.IsDefined(settings.GraphicsBackend)) settings.GraphicsBackend = BrowserGraphicsBackend.Default;
        if (!Enum.IsDefined(settings.UserAgentMode)) settings.UserAgentMode = BrowserUserAgentMode.Default;
        settings.LastTransparentOpacity = Math.Clamp(settings.LastTransparentOpacity, 0.35, 0.99);
        settings.WindowWidth = Math.Clamp(settings.WindowWidth, 180, 4096);
        settings.WindowHeight = Math.Clamp(settings.WindowHeight, 480, 4096);
        settings.TarouWindowSizes ??= [];
        foreach (var size in settings.TarouWindowSizes.Values)
        {
            if (size is null) continue;
            size.Width = Math.Clamp(size.Width, 200, 4096);
            size.Height = Math.Clamp(size.Height, 200, 4096);
        }
        settings.ManualProxy = settings.ManualProxy.Trim();
        settings.PacUrl = settings.PacUrl?.Trim() ?? string.Empty;
        settings.SidebarSectionRatio = double.IsFinite(settings.SidebarSectionRatio) ? Math.Clamp(settings.SidebarSectionRatio, 0.15, 0.85) : .5;
        SidebarLayoutPolicy.Normalize(settings);
        settings.SidebarWidth = Math.Clamp(settings.SidebarWidth, 28, 68);
        settings.BookmarkBarScale = double.IsFinite(settings.BookmarkBarScale)
            ? Math.Clamp(settings.BookmarkBarScale, .75, 2) : 1;
        settings.BookmarkEmbeddedMaxRows = Math.Clamp(settings.BookmarkEmbeddedMaxRows, 1, 3);
#pragma warning disable CS0618
        settings.ProgramDataDirectory = settings.ProgramDataDirectory?.Trim() ?? string.Empty;
#pragma warning restore CS0618
        settings.CacheDirectory = settings.CacheDirectory?.Trim() ?? string.Empty;
        settings.CookiesDirectory = settings.CookiesDirectory?.Trim() ?? string.Empty;
        settings.Bookmarks ??= [];
        settings.ShortcutBindings ??= [];
        settings.BookmarkShortcuts ??= [];
        if (!string.IsNullOrWhiteSpace(settings.BookmarkKey) &&
            !string.IsNullOrWhiteSpace(settings.ShortcutBookmarkId) &&
            !settings.BookmarkShortcuts.Any(x => x.BookmarkId == settings.ShortcutBookmarkId &&
                x.Gesture == settings.BookmarkKey))
            settings.BookmarkShortcuts.Add(new BookmarkShortcutEntry
            {
                Gesture = settings.BookmarkKey, BookmarkId = settings.ShortcutBookmarkId
            });
        if (settings.ShortcutBindings.Count == 0)
        {
            AddLegacyBinding(settings.ShortcutBindings, settings.BackKey, ShortcutActions.Back);
            AddLegacyBinding(settings.ShortcutBindings, settings.ForwardKey, ShortcutActions.Forward);
            AddLegacyBinding(settings.ShortcutBindings, settings.ReloadKey, ShortcutActions.Reload);
            AddLegacyBinding(settings.ShortcutBindings, settings.HomeKey, ShortcutActions.Home);
            AddLegacyBinding(settings.ShortcutBindings, settings.IncreaseOpacityKey, ShortcutActions.IncreaseOpacity);
            AddLegacyBinding(settings.ShortcutBindings, settings.DecreaseOpacityKey, ShortcutActions.DecreaseOpacity);
            AddLegacyBinding(settings.ShortcutBindings, settings.ToggleTransparencyKey, ShortcutActions.ToggleTransparency);
            AddLegacyBinding(settings.ShortcutBindings, settings.BossKey, ShortcutActions.BossKey);
            settings.ShortcutBindings.AddRange(settings.BookmarkShortcuts
                .Where(x => !string.IsNullOrWhiteSpace(x.Gesture))
                .Select(x => new ShortcutBindingEntry
                {
                    Gesture = x.Gesture, Action = ShortcutActions.Bookmark, BookmarkId = x.BookmarkId
                }));
        }
        foreach (var binding in settings.ShortcutBindings)
        {
            if (string.IsNullOrWhiteSpace(binding.Id)) binding.Id = Guid.NewGuid().ToString("N");
            binding.Gesture = ShortcutService.Normalize(binding.Gesture);
            binding.Action ??= ShortcutActions.Back;
            if (binding.Action is not (ShortcutActions.Back or ShortcutActions.Forward or
                ShortcutActions.Reload or ShortcutActions.Home or ShortcutActions.QuickAccess or ShortcutActions.IncreaseOpacity or
                ShortcutActions.DecreaseOpacity or ShortcutActions.ToggleTransparency or
                ShortcutActions.BossKey or ShortcutActions.Bookmark))
                binding.Action = ShortcutActions.Back;
            binding.BookmarkId ??= string.Empty;
        }
        settings.BookmarkKey = string.Empty;
        settings.ShortcutBookmarkId = string.Empty;
        settings.UserScripts ??= [];
        foreach (var script in settings.UserScripts)
        {
            if (string.IsNullOrWhiteSpace(script.Id)) script.Id = Guid.NewGuid().ToString("N");
            script.Address ??= string.Empty;
            script.Source ??= string.Empty;
            script.Name ??= string.Empty;
            script.Version ??= string.Empty;
            script.Requires ??= [];
            script.Resources ??= [];
        }
        if (!System.Text.RegularExpressions.Regex.IsMatch(settings.AccentColor ?? "", "^#[0-9a-fA-F]{6}$"))
            settings.AccentColor = AppSettings.DefaultAccentColor;
        foreach (var bookmark in settings.Bookmarks)
        {
            bookmark.IconText = Bookmark.NormalizeIconText(bookmark.IconText);
            if (!System.Text.RegularExpressions.Regex.IsMatch(bookmark.IconColor ?? "", "^#[0-9a-fA-F]{6}$"))
                bookmark.IconColor = AppSettings.DefaultAccentColor;
            if (string.IsNullOrWhiteSpace(bookmark.Id)) bookmark.Id = Guid.NewGuid().ToString("N");
            if (bookmark.Title == "主页" && bookmark.Url == "https://game.granbluefantasy.jp/")
                bookmark.Url = AppSettings.DefaultHomeUrl;
        }
        settings.ExtensionFolders ??= [];
        settings.Extensions ??= [];
        settings.ToolOrder = (settings.ToolOrder ?? []).Where(x => !string.IsNullOrWhiteSpace(x) && x != "more").Distinct().ToList();
        settings.HiddenTools = (settings.HiddenTools ?? []).Where(x => !string.IsNullOrWhiteSpace(x) && x != "more").Distinct().ToList();
        foreach (var extension in settings.Extensions)
        {
            extension.Name ??= string.Empty;
            extension.FolderPath ??= string.Empty;
            extension.ExtensionId ??= string.Empty;
            extension.LoadedFolderPath ??= string.Empty;
            extension.ManifestKey ??= string.Empty;
            if (string.IsNullOrWhiteSpace(extension.Id)) extension.Id = Guid.NewGuid().ToString("N");
            extension.AllowedSites ??= [];
            extension.GrantedOptionalPermissions ??= [];
            if (!Enum.IsDefined(extension.SiteAccess)) extension.SiteAccess = ExtensionSiteAccess.NoSites;
        }
        foreach (var folder in settings.ExtensionFolders)
        {
            if (settings.Extensions.Any(x => x.FolderPath.Equals(folder, StringComparison.OrdinalIgnoreCase))) continue;
            settings.Extensions.Add(new BrowserExtensionEntry
            {
                FolderPath = folder,
                Name = Path.GetFileName(folder.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)),
                Enabled = true
            });
        }
        settings.ExtensionFolders.Clear();
    }

    private static void AddLegacyBinding(List<ShortcutBindingEntry> bindings, string gesture, string action)
    {
        if (!string.IsNullOrWhiteSpace(gesture))
            bindings.Add(new ShortcutBindingEntry { Gesture = gesture, Action = action });
    }

    internal static JsonObject CreateSettingsDocument(AppSettings settings)
    {
        var document = JsonSerializer.SerializeToNode(settings, JsonOptions)!.AsObject();
        document.Remove(nameof(AppSettings.Bookmarks));
        return document;
    }

    public async Task ExportSettingsAsync(string path)
    {
        Normalize(Current);
        var document = CreateSettingsDocument(Current);
        document.Remove(nameof(AppSettings.CookiesDirectory));
        document.Remove("ProgramDataDirectory");
        document.Insert(0, "BackupType", "Grancypher.Settings");
        await WriteJsonAsync(path, document);
    }

    public async Task ImportSettingsAsync(string path)
    {
        var json = await File.ReadAllTextAsync(path);
        var document = System.Text.Json.Nodes.JsonNode.Parse(json)?.AsObject()
            ?? throw new InvalidDataException("这不是程序设置备份文件。");
        if (document["BackupType"]?.GetValue<string>() != "Grancypher.Settings")
            throw new InvalidDataException("这不是 Grancypher 程序设置备份文件。");
        document.Remove("BackupType");
        var imported = document.Deserialize<AppSettings>(JsonOptions)
            ?? throw new InvalidDataException("备份文件中没有有效的程序设置。");
        MigrateBrowserOptimizations(imported, document.ContainsKey(nameof(AppSettings.BackgroundResourceLoadingOptimizationEnabled)));
        Normalize(imported);
        foreach (var setting in Current.AdditionalSettings)
            imported.AdditionalSettings.TryAdd(setting.Key, setting.Value);
        imported.Bookmarks = Current.Bookmarks;
        imported.CookiesDirectory = Current.CookiesDirectory;
#pragma warning disable CS0618
        imported.ProgramDataDirectory = string.Empty;
#pragma warning restore CS0618
        await _saveGate.WaitAsync();
        try
        {
            await WriteJsonAsync(_settingsPath, CreateSettingsDocument(imported));
            Current = imported;
        }
        finally { _saveGate.Release(); }
    }

    public Task ExportBookmarksAsync(string path) => WriteJsonAsync(path, Current.Bookmarks);

    public async Task ImportBookmarksAsync(string path)
    {
        await using var stream = File.OpenRead(path);
        var bookmarks = await JsonSerializer.DeserializeAsync<List<Bookmark>>(stream, JsonOptions)
            ?? throw new InvalidDataException("备份文件中没有有效的书签。");
        var holder = new AppSettings { Bookmarks = bookmarks };
        Normalize(holder);
        await _saveGate.WaitAsync();
        try
        {
            await WriteJsonAsync(_bookmarksPath, holder.Bookmarks);
            Current.Bookmarks = holder.Bookmarks;
            _bookmarksLoadFailed = false;
        }
        finally { _saveGate.Release(); }
    }

    private static async Task WriteJsonAsync<T>(string path, T value)
    {
        var json = JsonSerializer.Serialize(value, JsonOptions);
        if (File.Exists(path) && await File.ReadAllTextAsync(path).ConfigureAwait(false) == json) return;
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var temporaryPath = path + ".tmp";
        await File.WriteAllTextAsync(temporaryPath, json).ConfigureAwait(false);
        File.Move(temporaryPath, path, true);
    }

    private static void WriteJson<T>(string path, T value)
    {
        var json = JsonSerializer.Serialize(value, JsonOptions);
        if (File.Exists(path) && File.ReadAllText(path) == json) return;
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var temporaryPath = path + ".tmp";
        File.WriteAllText(temporaryPath, json);
        File.Move(temporaryPath, path, true);
    }
}
