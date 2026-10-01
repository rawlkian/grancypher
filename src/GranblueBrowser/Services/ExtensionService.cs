using System.Text.Json;
using GranblueBrowser.Models;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

public sealed class ExtensionService
{
    private readonly SemaphoreSlim _gate = new(1, 1);
    private readonly Dictionary<string, CoreWebView2BrowserExtension> _installed = new(StringComparer.OrdinalIgnoreCase);

    public event Action? Changed;

    public async Task LoadConfiguredAsync(CoreWebView2 webView)
    {
        await _gate.WaitAsync();
        try
        {
            var profile = webView.Profile;
            var existing = await profile.GetBrowserExtensionsAsync();
            foreach (var entry in AppServices.Settings.Current.Extensions)
            {
                try
                {
                    ReadManifest(entry);
                    try { TarouCompatibilityService.Prepare(entry); }
                    catch (Exception ex) { AppServices.Log($"Tarou contribution compatibility unavailable: {ex.Message}"); }
                    var extension = existing.FirstOrDefault(x => x.Id == entry.ExtensionId);
                    if (extension is null)
                        extension = await profile.AddBrowserExtensionAsync(entry.FolderPath);
                    if (extension.IsEnabled != entry.Enabled) await extension.EnableAsync(entry.Enabled);
                    entry.ExtensionId = extension.Id;
                    entry.Name = extension.Name;
                    _installed[entry.FolderPath] = extension;
                    AppServices.Log($"Extension ready: {entry.Name} {entry.Version}, enabled={entry.Enabled}");
                }
                catch (Exception ex)
                {
                    AppServices.Log($"Extension failed: {entry.FolderPath}: {ex}");
                }
            }
            await AppServices.Settings.SaveAsync();
            Changed?.Invoke();
        }
        finally { _gate.Release(); }
    }

    public async Task<BrowserExtensionEntry> AddAsync(CoreWebView2Profile? profile, string folder)
    {
        var fullPath = Path.GetFullPath(folder);
        if (AppServices.Settings.Current.Extensions.Any(x => x.FolderPath.Equals(fullPath, StringComparison.OrdinalIgnoreCase)))
            throw new InvalidOperationException("该插件文件夹已添加。");
        var entry = new BrowserExtensionEntry { FolderPath = fullPath };
        ReadManifest(entry);
        TarouCompatibilityService.Prepare(entry);
        await _gate.WaitAsync();
        try
        {
            if (profile is not null)
            {
                var extension = await profile.AddBrowserExtensionAsync(fullPath);
                entry.ExtensionId = extension.Id;
                entry.Name = extension.Name;
                _installed[fullPath] = extension;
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
            if (extension is not null) await extension.EnableAsync(enabled);
            entry.Enabled = enabled;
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
            _installed.Remove(entry.FolderPath);
            AppServices.Settings.Current.Extensions.Remove(entry);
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
        var action = ObjectValue(manifest, "action") ?? ObjectValue(manifest, "browser_action");
        entry.PopupPage = action is { } actionObject ? StringValue(actionObject, "default_popup") : string.Empty;
        entry.OptionsPage = StringValue(manifest, "options_page");
        if (string.IsNullOrEmpty(entry.OptionsPage) && ObjectValue(manifest, "options_ui") is { } options)
            entry.OptionsPage = StringValue(options, "page");
        var iconValue = action is { } actionWithIcon && actionWithIcon.TryGetProperty("default_icon", out var actionIcon)
            ? actionIcon : manifest.TryGetProperty("icons", out var manifestIcon) ? manifestIcon : default;
        var iconRelative = IconValue(iconValue);
        var iconPath = string.IsNullOrWhiteSpace(iconRelative) ? string.Empty : Path.GetFullPath(Path.Combine(folder, iconRelative));
        entry.IconPath = iconPath.StartsWith(folder.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar,
            StringComparison.OrdinalIgnoreCase) && File.Exists(iconPath) ? iconPath : string.Empty;
    }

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
            .OrderByDescending(x => int.TryParse(x.Name, out var size) ? size : 0)
            .Select(x => x.Value.GetString() ?? string.Empty)
            .FirstOrDefault() ?? string.Empty;
    }

    private static string ResolveName(string folder, string name, string locale)
    {
        if (!name.StartsWith("__MSG_", StringComparison.Ordinal) || !name.EndsWith("__", StringComparison.Ordinal)) return name;
        var key = name[6..^2];
        var path = Path.Combine(folder, "_locales", locale, "messages.json");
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
