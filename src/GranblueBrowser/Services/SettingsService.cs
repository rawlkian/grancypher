using System.Text.Json;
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
    private readonly SemaphoreSlim _saveGate = new(1, 1);

    public SettingsService(string appDataDirectory)
    {
        _settingsPath = Path.Combine(appDataDirectory, "settings.json");
    }

    public AppSettings Current { get; private set; } = new();

    public async Task LoadAsync()
    {
        if (!File.Exists(_settingsPath))
        {
            await SaveAsync();
            return;
        }

        try
        {
            await using var stream = File.OpenRead(_settingsPath);
            Current = await JsonSerializer.DeserializeAsync<AppSettings>(stream, JsonOptions) ?? new AppSettings();
            Normalize(Current);
        }
        catch (Exception ex) when (ex is IOException or JsonException or UnauthorizedAccessException)
        {
            AppServices.Log($"Could not load settings, using defaults: {ex.Message}");
            Current = new AppSettings();
        }
    }

    public async Task SaveAsync()
    {
        await _saveGate.WaitAsync().ConfigureAwait(false);
        try
        {
            Normalize(Current);
            Directory.CreateDirectory(Path.GetDirectoryName(_settingsPath)!);

            var temporaryPath = _settingsPath + ".tmp";
            await using (var stream = File.Create(temporaryPath))
            {
                await JsonSerializer.SerializeAsync(stream, Current, JsonOptions).ConfigureAwait(false);
            }

            File.Move(temporaryPath, _settingsPath, true);
        }
        finally
        {
            _saveGate.Release();
        }
    }

    public void Save()
    {
        _saveGate.Wait();
        try
        {
            Normalize(Current);
            Directory.CreateDirectory(Path.GetDirectoryName(_settingsPath)!);
            var temporaryPath = _settingsPath + ".tmp";
            File.WriteAllText(temporaryPath, JsonSerializer.Serialize(Current, JsonOptions));
            File.Move(temporaryPath, _settingsPath, true);
        }
        finally
        {
            _saveGate.Release();
        }
    }

    private static void Normalize(AppSettings settings)
    {
        settings.HomeUrl = Uri.TryCreate(settings.HomeUrl, UriKind.Absolute, out _)
            ? settings.HomeUrl
            : AppSettings.DefaultHomeUrl;
        if (settings.HomeUrl == "https://game.granbluefantasy.jp/")
            settings.HomeUrl = AppSettings.DefaultHomeUrl;
        settings.WindowOpacity = Math.Clamp(settings.WindowOpacity, 0.35, 1.0);
        settings.MaterialStrength = double.IsFinite(settings.MaterialStrength)
            ? Math.Clamp(settings.MaterialStrength, 0, 1) : 1;
        if (!Enum.IsDefined(settings.Language)) settings.Language = AppLanguage.SimplifiedChinese;
        settings.LastTransparentOpacity = Math.Clamp(settings.LastTransparentOpacity, 0.35, 0.99);
        settings.WindowWidth = Math.Clamp(settings.WindowWidth, 360, 4096);
        settings.WindowHeight = Math.Clamp(settings.WindowHeight, 480, 4096);
        settings.ManualProxy = settings.ManualProxy.Trim();
        settings.PacUrl = settings.PacUrl?.Trim() ?? string.Empty;
        settings.SidebarSectionRatio = Math.Clamp(settings.SidebarSectionRatio, 0.15, 0.85);
        settings.ProgramDataDirectory = settings.ProgramDataDirectory?.Trim() ?? string.Empty;
        settings.Bookmarks ??= [];
        settings.BookmarkShortcuts ??= [];
        if (!string.IsNullOrWhiteSpace(settings.BookmarkKey) &&
            !string.IsNullOrWhiteSpace(settings.ShortcutBookmarkId) &&
            !settings.BookmarkShortcuts.Any(x => x.BookmarkId == settings.ShortcutBookmarkId &&
                x.Gesture == settings.BookmarkKey))
            settings.BookmarkShortcuts.Add(new BookmarkShortcutEntry
            {
                Gesture = settings.BookmarkKey, BookmarkId = settings.ShortcutBookmarkId
            });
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
            settings.AccentColor = "#338FC1";
        foreach (var bookmark in settings.Bookmarks)
        {
            if (string.IsNullOrWhiteSpace(bookmark.Id)) bookmark.Id = Guid.NewGuid().ToString("N");
            if (bookmark.Title == "主页" && bookmark.Url == "https://game.granbluefantasy.jp/")
                bookmark.Url = AppSettings.DefaultHomeUrl;
        }
        settings.ExtensionFolders ??= [];
        settings.Extensions ??= [];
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
}
