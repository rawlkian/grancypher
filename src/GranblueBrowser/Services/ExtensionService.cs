using System.Text.Json;
using GranblueBrowser.Models;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

public sealed class ExtensionService
{
    private readonly SemaphoreSlim _gate = new(1, 1);
    private readonly Dictionary<string, CoreWebView2BrowserExtension> _installed = new(StringComparer.OrdinalIgnoreCase);
    private ExtensionUserScriptsBridge? _userScriptsBridge;
    private readonly List<CoreWebView2> _views = [];
    internal Func<BrowserExtensionEntry, JsonElement, Task<JsonElement>>? UserScriptMessageHandler { get; set; }

    public async Task RegisterViewAsync(CoreWebView2 core)
    {
        if (!_views.Contains(core)) _views.Add(core);
        if (_userScriptsBridge is not null) await _userScriptsBridge.Runtime.RegisterViewAsync(core);
    }

    public void UnregisterView(CoreWebView2 core)
    {
        _views.Remove(core);
        _userScriptsBridge?.Runtime.UnregisterView(core);
    }

    internal Task DeliverUserScriptPortAsync(string id, JsonElement message, bool closed) =>
        _userScriptsBridge?.Runtime.DeliverPortAsync(id, message, closed) ?? Task.CompletedTask;

    public event Action? Changed;

    public static bool IsTarou(BrowserExtensionEntry entry) => entry.Name.Equals("Tarou", StringComparison.OrdinalIgnoreCase);
    public static bool IsEffective(BrowserExtensionEntry entry) => entry.Enabled &&
        (IsTarou(entry) || AppServices.Settings.Current.ChromeExtensionsEnabled) && entry.IsLoaded;
    public void NotifyChanged() => Changed?.Invoke();

    private static async Task DisableUnmanagedAsync(CoreWebView2Profile profile)
    {
        var settings = AppServices.Settings.Current;
        foreach (var extension in await profile.GetBrowserExtensionsAsync())
        {
            if (extension.Id == ExtensionCaptureBroker.ExtensionId) continue;
            if (settings.Extensions.Any(x => x.ExtensionId == extension.Id && x.Enabled &&
                    (IsTarou(x) || settings.ChromeExtensionsEnabled))) continue;
            await extension.EnableAsync(false);
            BrowserPopupService.CloseExtensionWindows(extension.Id);
        }
    }

    private string PrepareFolder(BrowserExtensionEntry entry, bool restore = false)
    {
        if (IsTarou(entry))
        {
            // Do not load an unadapted worker: it could attach a native debugger and show a warning.
            TarouCompatibilityService.Prepare(entry);
            return entry.FolderPath;
        }
        if (entry.AllowUserScripts && _userScriptsBridge is null)
        {
            _userScriptsBridge = new ExtensionUserScriptsBridge();
            _userScriptsBridge.Runtime.NativeMessage = (extension, request) => UserScriptMessageHandler is { } handler
                ? handler(extension, request) : Task.FromException<JsonElement>(new InvalidOperationException("Extension background bridge is unavailable"));
        }
        return ExtensionManifestPolicy.Prepare(entry, AppServices.ConfigurationDirectory, _userScriptsBridge, restore);
    }

    public async Task ApplyExperimentalStateAsync(CoreWebView2Profile? profile)
    {
        if (profile is null) return;
        await _gate.WaitAsync();
        try
        {
            await DisableUnmanagedAsync(profile);
            if (_userScriptsBridge is not null) await _userScriptsBridge.Runtime.SynchronizeEntriesAsync(AppServices.Settings.Current.Extensions);
            var failures = new List<string>();
            foreach (var entry in AppServices.Settings.Current.Extensions.Where(x => !IsTarou(x)))
            {
                try
                {
                    if (AppServices.Settings.Current.ChromeExtensionsEnabled && entry.Enabled)
                    {
                        if (!entry.IsLoaded) await InstallAsync(profile, entry);
                    }
                    else
                    {
                        var extension = await FindAsync(profile, entry);
                        if (extension is not null) await extension.EnableAsync(false);
                        entry.IsLoaded = false;
                        BrowserPopupService.CloseExtensionWindows(entry.ExtensionId);
                    }
                }
                catch (Exception ex) { entry.LoadError = ex.Message; failures.Add(entry.Name + ": " + ex.Message); }
            }
            await AppServices.Settings.SaveAsync();
            Changed?.Invoke();
            if (_userScriptsBridge is not null) await _userScriptsBridge.Runtime.RebuildAsync();
            if (failures.Count > 0) throw new InvalidOperationException(string.Join("\n", failures));
        }
        finally { _gate.Release(); }
    }

    private async Task InstallAsync(CoreWebView2Profile profile, BrowserExtensionEntry entry, bool restore = false)
    {
        entry.LoadError = string.Empty;
        entry.IsLoading = true;
        try
        {
            if (entry.ExtensionId == ExtensionCaptureBroker.ExtensionId) throw new InvalidOperationException("This extension identity is reserved for the host capture bridge.");
            var previous = await FindAsync(profile, entry);
            if (previous is not null) await previous.EnableAsync(false);
            entry.IsLoaded = false;
            ReadManifest(entry);
            var folder = PrepareFolder(entry, restore && previous is not null);
            if (entry.ExtensionId == ExtensionCaptureBroker.ExtensionId)
            {
                entry.ExtensionId = string.Empty;
                throw new InvalidOperationException("This extension identity is reserved for the host capture bridge.");
            }
            if (AppServices.Settings.Current.Extensions.Any(x => x.Id != entry.Id && x.ExtensionId == entry.ExtensionId))
            {
                entry.ExtensionId = string.Empty; // A failed copy must never disable or remove the existing owner.
                throw new InvalidOperationException("已有相同身份的插件，请重新加载已添加的插件，或先将它移除。");
            }
            if (_userScriptsBridge is not null && !IsTarou(entry) && entry.AllowUserScripts)
            {
                foreach (var view in _views.ToArray())
                {
                    if (!_views.Contains(view)) continue;
                    try { await _userScriptsBridge.Runtime.RegisterViewAsync(view); }
                    catch when (!_views.Contains(view)) { }
                }
                await _userScriptsBridge.Runtime.ConfigureAsync(entry, folder);
            }
            // Updating bridge files and re-enabling preserves the native registration.
            // AddBrowserExtensionAsync emits onInstalled even for the same folder.
            var extension = restore && previous is not null ? previous : await profile.AddBrowserExtensionAsync(folder);
            entry.ExtensionId = extension.Id;
            entry.LoadedFolderPath = folder;
            _installed[entry.FolderPath] = extension;
            await extension.EnableAsync(entry.Enabled && (IsTarou(entry) || AppServices.Settings.Current.ChromeExtensionsEnabled));
            entry.IsLoaded = extension.IsEnabled;
            entry.IsLoading = false;
            if (!entry.IsLoaded) throw new InvalidOperationException("插件未能启用，请检查插件版本与浏览器兼容性。");
            if (_userScriptsBridge is not null) await _userScriptsBridge.Runtime.RebuildAsync();
        }
        catch (Exception ex)
        {
            entry.IsLoaded = false;
            entry.IsLoading = false;
            entry.LoadError = ex.Message;
            if (_userScriptsBridge is not null)
                try { await _userScriptsBridge.Runtime.RebuildAsync(); }
                catch (Exception cleanup) { AppServices.Log($"Extension script cleanup failed: {cleanup.Message}"); }
            throw;
        }
    }

    public async Task ReloadAsync(CoreWebView2Profile? profile, BrowserExtensionEntry entry)
    {
        if (profile is null) throw new InvalidOperationException("浏览器尚未初始化。");
        await _gate.WaitAsync();
        try
        {
            BrowserPopupService.CloseExtensionWindows(entry.ExtensionId);
            await InstallAsync(profile, entry);
            await AppServices.Settings.SaveAsync();
            Changed?.Invoke();
        }
        finally { _gate.Release(); }
    }

    public async Task LoadConfiguredAsync(CoreWebView2 webView)
    {
        await _gate.WaitAsync();
        try
        {
            var profile = webView.Profile;
            await DisableUnmanagedAsync(profile);
            if (_userScriptsBridge is not null) await _userScriptsBridge.Runtime.SynchronizeEntriesAsync(AppServices.Settings.Current.Extensions);
            foreach (var entry in AppServices.Settings.Current.Extensions)
            {
                try
                {
                    ReadManifest(entry);
                    if (!IsTarou(entry) && !AppServices.Settings.Current.ChromeExtensionsEnabled || !entry.Enabled)
                    {
                        var installed = await FindAsync(profile, entry);
                        if (installed is not null) await installed.EnableAsync(false);
                        entry.IsLoaded = false;
                        continue;
                    }
                    // A second browser pane shares this profile; avoid reloading
                    // background workers and closing existing extension windows.
                    if (!entry.IsLoaded) await InstallAsync(profile, entry, restore:true);
                    AppServices.Log($"Extension ready: {entry.Name} {entry.Version}, enabled={entry.Enabled}");
                }
                catch (Exception ex)
                {
                    entry.IsLoaded = false;
                    entry.LoadError = ex.Message;
                    try
                    {
                        var installed = await FindAsync(profile, entry);
                        if (installed is not null) await installed.EnableAsync(false);
                        BrowserPopupService.CloseExtensionWindows(entry.ExtensionId);
                    }
                    catch (Exception cleanup) { AppServices.Log($"Could not disable failed extension: {cleanup.Message}"); }
                    AppServices.Log($"Extension failed: {entry.FolderPath}: {ex}");
                }
            }
            if (_userScriptsBridge is not null) await _userScriptsBridge.Runtime.RebuildAsync();
            await AppServices.Settings.SaveAsync();
            Changed?.Invoke();
        }
        finally { _gate.Release(); }
    }

    public async Task<BrowserExtensionEntry> AddAsync(CoreWebView2Profile? profile, string folder, BrowserExtensionEntry? configuration = null)
    {
        var fullPath = Path.GetFullPath(folder);
        if (AppServices.Settings.Current.Extensions.Any(x => x.FolderPath.Equals(fullPath, StringComparison.OrdinalIgnoreCase)))
            throw new InvalidOperationException("该插件文件夹已添加。");
        if (!AppServices.Settings.Current.ChromeExtensionsEnabled)
            throw new InvalidOperationException("请先启用 Chrome 插件支持。");
        var entry = configuration ?? new BrowserExtensionEntry { PinnedToToolbar = false };
        entry.FolderPath = fullPath;
        ReadManifest(entry);
        if (IsTarou(entry)) throw new InvalidOperationException("太郎请在设置中的“太郎”页面添加。");
        await _gate.WaitAsync();
        try
        {
            if (profile is not null)
            {
                await InstallAsync(profile, entry);
            }
            AppServices.Settings.Current.Extensions.Add(entry);
            await AppServices.Settings.SaveAsync();
            Changed?.Invoke();
            return entry;
        }
        finally { _gate.Release(); }
    }

    public async Task<BrowserExtensionEntry> SetTarouFolderAsync(CoreWebView2Profile? profile, string folder)
    {
        var entry = new BrowserExtensionEntry { FolderPath = Path.GetFullPath(folder) };
        ReadManifest(entry);
        if (!entry.Name.Equals("Tarou", StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("所选文件夹不是太郎插件（manifest.json 中的名称应为 Tarou）。");
        if (!File.Exists(Path.Combine(entry.FolderPath, "src", "views", "sidePanel", "main.html")))
            throw new InvalidOperationException("所选太郎文件夹缺少侧边栏页面。请选包含完整插件文件的根目录。");
        TarouCompatibilityService.Prepare(entry);

        await _gate.WaitAsync();
        try
        {
            var previous = AppServices.Settings.Current.Extensions.FirstOrDefault(
                x => x.Name.Equals("Tarou", StringComparison.OrdinalIgnoreCase));
            if (previous is not null && previous.FolderPath.Equals(entry.FolderPath, StringComparison.OrdinalIgnoreCase))
                return previous;

            CoreWebView2BrowserExtension? installed = null;
            if (profile is not null)
            {
                installed = await profile.AddBrowserExtensionAsync(entry.FolderPath);
                entry.ExtensionId = installed.Id;
                entry.Name = installed.Name;
                entry.IsLoaded = installed.IsEnabled;
            }

            try
            {
                if (previous is not null)
                {
                    var old = await FindAsync(profile, previous);
                    if (old is not null && old.Id != installed?.Id) await old.RemoveAsync();
                    _installed.Remove(previous.FolderPath);
                    AppServices.Settings.Current.Extensions.Remove(previous);
                }
            }
            catch
            {
                if (installed is not null && installed.Id != previous?.ExtensionId)
                    await installed.RemoveAsync();
                throw;
            }

            if (installed is not null) _installed[entry.FolderPath] = installed;
            AppServices.Settings.Current.Extensions.Add(entry);
            await AppServices.Settings.SaveAsync();
            Changed?.Invoke();
            return entry;
        }
        finally { _gate.Release(); }
    }

    public async Task SetEnabledAsync(CoreWebView2Profile? profile, BrowserExtensionEntry entry, bool enabled)
    {
        await _gate.WaitAsync();
        try
        {
            var extension = await FindAsync(profile, entry);
            if (enabled && profile is not null && (extension is null || !IsTarou(entry) && !entry.IsLoaded) &&
                (IsTarou(entry) || AppServices.Settings.Current.ChromeExtensionsEnabled))
            {
                var previousEnabled = entry.Enabled;
                entry.Enabled = true;
                try { await InstallAsync(profile, entry); extension = await FindAsync(profile, entry); }
                catch { entry.Enabled = previousEnabled; throw; }
            }
            if (extension is not null) await extension.EnableAsync(enabled &&
                (IsTarou(entry) || AppServices.Settings.Current.ChromeExtensionsEnabled));
            entry.Enabled = enabled;
            entry.IsLoaded = extension?.IsEnabled == true;
            if (!entry.IsLoaded) BrowserPopupService.CloseExtensionWindows(entry.ExtensionId);
            if (_userScriptsBridge is not null) await _userScriptsBridge.Runtime.RebuildAsync();
            await AppServices.Settings.SaveAsync();
            Changed?.Invoke();
        }
        finally { _gate.Release(); }
    }

    public async Task RemoveAsync(CoreWebView2Profile? profile, BrowserExtensionEntry entry)
    {
        await _gate.WaitAsync();
        try
        {
            var extension = await FindAsync(profile, entry);
            if (extension is not null) await extension.RemoveAsync();
            BrowserPopupService.CloseExtensionWindows(entry.ExtensionId);
            _installed.Remove(entry.FolderPath);
            AppServices.Settings.Current.Extensions.Remove(entry);
            entry.Enabled = false;
            if (_userScriptsBridge is not null) await _userScriptsBridge.Runtime.RebuildAsync();
            AppServices.Settings.Current.ToolOrder.Remove("extension:" + entry.Id);
            await AppServices.Settings.SaveAsync();
            Changed?.Invoke();
        }
        finally { _gate.Release(); }
    }

    private async Task<CoreWebView2BrowserExtension?> FindAsync(CoreWebView2Profile? profile, BrowserExtensionEntry entry)
    {
        if (_installed.TryGetValue(entry.FolderPath, out var cached)) return cached;
        if (profile is null || string.IsNullOrEmpty(entry.ExtensionId)) return null;
        return (await profile.GetBrowserExtensionsAsync()).FirstOrDefault(x => x.Id == entry.ExtensionId);
    }

    public static void ReadManifest(BrowserExtensionEntry entry)
    {
        var folder = Path.GetFullPath(Environment.ExpandEnvironmentVariables(entry.FolderPath));
        var manifestPath = Path.Combine(folder, "manifest.json");
        if (!File.Exists(manifestPath)) throw new FileNotFoundException("插件文件夹内没有 manifest.json。", manifestPath);
        using var document = JsonDocument.Parse(File.ReadAllText(manifestPath));
        var manifest = document.RootElement;
        entry.FolderPath = folder;
        entry.Name = ResolveName(folder, StringValue(manifest, "name"), StringValue(manifest, "default_locale"));
        entry.Version = StringValue(manifest, "version");
        var action = ObjectValue(manifest, "action") ?? ObjectValue(manifest, "browser_action") ?? ObjectValue(manifest, "page_action");
        entry.PopupPage = action is { } actionObject ? StringValue(actionObject, "default_popup") : string.Empty;
        entry.OptionsPage = StringValue(manifest, "options_page");
        entry.SidePanelPage = ObjectValue(manifest, "side_panel") is { } sidePanel ? StringValue(sidePanel, "default_path") : string.Empty;
        entry.Permissions = StringArray(manifest, "permissions").Where(x => !ExtensionManifestPolicy.IsHostPattern(x)).ToList();
        entry.OptionalPermissions = StringArray(manifest, "optional_permissions").Where(x => !ExtensionManifestPolicy.IsHostPattern(x)).ToList();
        entry.RequestedSites = StringArray(manifest, "host_permissions")
            .Concat(StringArray(manifest, "optional_host_permissions"))
            .Concat(StringArray(manifest, "permissions").Where(ExtensionManifestPolicy.IsHostPattern))
            .Concat(StringArray(manifest, "optional_permissions").Where(ExtensionManifestPolicy.IsHostPattern))
            .Concat(manifest.TryGetProperty("content_scripts", out var contentScripts) && contentScripts.ValueKind == JsonValueKind.Array
                ? contentScripts.EnumerateArray().SelectMany(x => StringArray(x, "matches")) : [])
            .Distinct().ToList();
        if (string.IsNullOrEmpty(entry.OptionsPage) && ObjectValue(manifest, "options_ui") is { } options)
            entry.OptionsPage = StringValue(options, "page");
        var iconValue = action is { } actionWithIcon && actionWithIcon.TryGetProperty("default_icon", out var actionIcon)
            ? actionIcon : manifest.TryGetProperty("icons", out var manifestIcon) ? manifestIcon : default;
        // Manifest paths are extension URLs: a leading slash means the extension root.
        var iconRelative = IconValue(iconValue).Replace('/', Path.DirectorySeparatorChar).TrimStart(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        var iconPath = string.IsNullOrWhiteSpace(iconRelative) ? string.Empty : Path.GetFullPath(Path.Combine(folder, iconRelative));
        entry.IconPath = iconPath.StartsWith(folder.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar,
            StringComparison.OrdinalIgnoreCase) && File.Exists(iconPath) ? iconPath : string.Empty;
    }

    private static IEnumerable<string> StringArray(JsonElement parent, string name) =>
        parent.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.Array
            ? value.EnumerateArray().Where(x => x.ValueKind == JsonValueKind.String).Select(x => x.GetString()!) : [];

    private static JsonElement? ObjectValue(JsonElement parent, string name) =>
        parent.ValueKind == JsonValueKind.Object && parent.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.Object
            ? value : null;

    private static string StringValue(JsonElement parent, string name) =>
        parent.ValueKind == JsonValueKind.Object && parent.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.String
            ? value.GetString() ?? string.Empty : string.Empty;

    private static string IconValue(JsonElement icon)
    {
        if (icon.ValueKind == JsonValueKind.String) return icon.GetString() ?? string.Empty;
        if (icon.ValueKind != JsonValueKind.Object) return string.Empty;
        return icon.EnumerateObject()
            .Where(x => x.Value.ValueKind == JsonValueKind.String)
            .OrderBy(x => Math.Abs((int.TryParse(x.Name, out var size) ? size : 0) - 32))
            .Select(x => x.Value.GetString() ?? string.Empty)
            .FirstOrDefault() ?? string.Empty;
    }

    private static string ResolveName(string folder, string name, string locale)
    {
        if (!name.StartsWith("__MSG_", StringComparison.Ordinal) || !name.EndsWith("__", StringComparison.Ordinal)) return name;
        var key = name[6..^2];
        var path = Path.GetFullPath(Path.Combine(folder, "_locales", locale, "messages.json"));
        if (!path.StartsWith(folder.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) return name;
        if (!File.Exists(path)) return name;
        try
        {
            using var document = JsonDocument.Parse(File.ReadAllText(path));
            foreach (var property in document.RootElement.EnumerateObject())
                if (property.Name.Equals(key, StringComparison.OrdinalIgnoreCase))
                    return StringValue(property.Value, "message");
        }
        catch (JsonException) { }
        return name;
    }
}
