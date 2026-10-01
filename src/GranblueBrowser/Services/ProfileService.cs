using System.Text.Json;
using System.Text.Json.Serialization;
using GranblueBrowser.Models;

namespace GranblueBrowser.Services;

public sealed class ProfileService(string directory, string? dataDirectory = null)
{
    private readonly string _dataDirectory = dataDirectory ?? Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "GranblueBrowser");
    public const string DefaultProfile = "Default";
    public static bool IsValidName(string name) => name.Length is > 0 and <= 48 &&
        name.All(c => char.IsLetterOrDigit(c) || c is '-' or '_') &&
        !new[] { "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
            "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9" }.Contains(name, StringComparer.OrdinalIgnoreCase);

    public string ResolveName(string name)
    {
        if (!IsValidName(name)) throw new ArgumentException("账户名称须为 1–48 个字母、数字、汉字、短横线或下划线，不能使用系统保留名称。");
        return List().FirstOrDefault(x => x.Equals(name, StringComparison.OrdinalIgnoreCase)) ?? name;
    }

    public IReadOnlyList<string> List()
    {
        var names = new List<string> { DefaultProfile };
        if (Directory.Exists(directory))
        {
            foreach (var path in Directory.EnumerateFiles(directory, "settings.*.json"))
            {
                var name = Path.GetFileName(path)[9..^5];
                if (IsValidName(name) && !names.Contains(name, StringComparer.OrdinalIgnoreCase)) names.Add(name);
            }
            var profileRoot = Path.Combine(directory, "Profiles");
            if (Directory.Exists(profileRoot))
                foreach (var path in Directory.EnumerateDirectories(profileRoot))
                {
                    var name = Path.GetFileName(path);
                    if (IsValidName(name) && File.Exists(Path.Combine(path, "settings.json")) &&
                        !names.Contains(name, StringComparer.OrdinalIgnoreCase)) names.Add(name);
                }
        }
        return names.OrderBy(x => x == DefaultProfile ? 0 : 1).ThenBy(x => x, StringComparer.OrdinalIgnoreCase).ToArray();
    }

    public string SettingsPath(string name)
    {
        name = ResolveName(name);
        var path = Path.Combine(ProfileDirectory(name), "settings.json");
        var legacy = LegacySettingsPath(name);
        return !File.Exists(path) && File.Exists(legacy) ? legacy : path;
    }

    public string ProfileDirectory(string name) => Path.Combine(directory, "Profiles", ResolveName(name));
    private string LegacySettingsPath(string name) => Path.Combine(directory,
        name == DefaultProfile ? "settings.json" : $"settings.{name}.json");

    public void MigrateLegacyProfile(string name)
    {
        name = ResolveName(name);
        var target = Path.Combine(ProfileDirectory(name), "settings.json");
        var legacy = LegacySettingsPath(name);
        if (File.Exists(target) || !File.Exists(legacy)) return;
        using var lease = AcquireLease(name, exclusive: true);
        if (File.Exists(target) || !File.Exists(legacy)) return;
        Directory.CreateDirectory(ProfileDirectory(name));
        var settings = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(legacy))!.AsObject();
        if (string.IsNullOrWhiteSpace(settings["CookiesDirectory"]?.GetValue<string>()) &&
            string.IsNullOrWhiteSpace(settings["ProgramDataDirectory"]?.GetValue<string>()))
            settings["CookiesDirectory"] = Path.Combine(_dataDirectory, "Profiles", name);
        var temporary = target + ".migration-" + Guid.NewGuid().ToString("N");
        File.WriteAllText(temporary, settings.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
        File.Move(temporary, target);
        File.Delete(legacy);
        var oldFlag = Path.Combine(directory, $"welcome-pending.{name}.flag");
        var newFlag = Path.Combine(ProfileDirectory(name), $"welcome-pending.{name}.flag");
        if (File.Exists(oldFlag) && !File.Exists(newFlag)) File.Move(oldFlag, newFlag);
    }

    // Shared leases allow multiple instances, but prevent removing an active profile.
    public FileStream AcquireLease(string name, bool exclusive = false)
    {
        name = ResolveName(name);
        var lockDirectory = Path.Combine(directory, ".profile-locks");
        Directory.CreateDirectory(lockDirectory);
        return new FileStream(Path.Combine(lockDirectory, name + ".lock"), FileMode.OpenOrCreate,
            FileAccess.ReadWrite, exclusive ? FileShare.None : FileShare.ReadWrite);
    }

    public bool IsInUse(string name)
    {
        try { using var lease = AcquireLease(name, exclusive: true); return false; }
        catch (IOException) { return true; }
    }

    public void Create(string name, AppLanguage language)
    {
        name = ResolveName(name.Trim());
        if (List().Contains(name, StringComparer.OrdinalIgnoreCase)) throw new InvalidOperationException("该账户配置已存在。");
        using var lease = AcquireLease(name, exclusive: true);
        var options = new JsonSerializerOptions { WriteIndented = true, Converters = { new JsonStringEnumConverter() } };
        var json = JsonSerializer.Serialize(new AppSettings
        {
            Language = language, CookiesDirectory = Path.Combine(ProfileDirectory(name), "WebView2")
        }, options);
        Directory.CreateDirectory(ProfileDirectory(name));
        // Never clone Cookies paths or login state from the currently active account.
        using var stream = new FileStream(SettingsPath(name), FileMode.CreateNew, FileAccess.Write, FileShare.None);
        using var writer = new StreamWriter(stream);
        writer.Write(json);
    }

    public string GetCookiesDirectory(string name)
    {
        name = ResolveName(name);
        if (!File.Exists(SettingsPath(name))) return Path.Combine(ProfileDirectory(name), "WebView2");
        using var document = JsonDocument.Parse(File.ReadAllText(SettingsPath(name)));
        var configured = document.RootElement.TryGetProperty("CookiesDirectory", out var cookies) ? cookies.GetString() : null;
        if (string.IsNullOrWhiteSpace(configured) &&
            document.RootElement.TryGetProperty("ProgramDataDirectory", out var legacy) && !string.IsNullOrWhiteSpace(legacy.GetString()))
            configured = Path.Combine(legacy.GetString()!, "WebView2");
        return Path.GetFullPath(string.IsNullOrWhiteSpace(configured)
            ? Path.Combine(ProfileDirectory(name), "WebView2") : configured);
    }

    public string GetCacheDirectory(string name)
    {
        var settingsPath = SettingsPath(name);
        if (!File.Exists(settingsPath)) return Path.Combine(_dataDirectory, "Cache");
        using var document = JsonDocument.Parse(File.ReadAllText(settingsPath));
        var configured = document.RootElement.TryGetProperty("CacheDirectory", out var cache) ? cache.GetString() : null;
        if (string.IsNullOrWhiteSpace(configured) && document.RootElement.TryGetProperty("ProgramDataDirectory", out var legacy) &&
            !string.IsNullOrWhiteSpace(legacy.GetString())) configured = Path.Combine(legacy.GetString()!, "Cache");
        return Path.GetFullPath(string.IsNullOrWhiteSpace(configured) ? Path.Combine(_dataDirectory, "Cache") : configured);
    }

    public bool IsCacheShared(string name)
    {
        var target = GetCacheDirectory(name);
        return List().Where(profile => !profile.Equals(name, StringComparison.OrdinalIgnoreCase))
            .Select(GetCacheDirectory).Any(other => ContainsPath(target, other) || ContainsPath(other, target));
    }

    public void Delete(string name, bool deleteCache = false)
    {
        name = ResolveName(name);
        if (name == DefaultProfile) throw new InvalidOperationException("默认配置不能删除。");
        MigrateLegacyProfile(name);
        using var lease = AcquireLease(name, exclusive: true);
        var source = SettingsPath(name);
        if (!File.Exists(source)) throw new FileNotFoundException("账户配置不存在。");
        var profileDirectory = ProfileDirectory(name);
        ValidateProfileFolderDeletion(name, profileDirectory, deleteCache);
        var cookiesDirectory = GetCookiesDirectory(name);
        ValidateDataDeletion(name, cookiesDirectory, cache: false);
        var cacheDirectory = GetCacheDirectory(name);
        if (deleteCache)
        {
            if (IsCacheShared(name)) throw new InvalidOperationException("缓存正在被其他配置共用，不能删除。");
            ValidateDataDeletion(name, cacheDirectory, cache: true);
        }
        if (deleteCache && Directory.Exists(cacheDirectory)) Directory.Delete(cacheDirectory, recursive: true);
        if (Directory.Exists(cookiesDirectory)) Directory.Delete(cookiesDirectory, recursive: true);
        Directory.Delete(profileDirectory, recursive: true);
        // Shared caches are protected even if sharing changed after the dialog opened.
    }

    private static bool ContainsPath(string parent, string child)
    {
        parent = Path.GetFullPath(parent).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        child = Path.GetFullPath(child).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        return parent.Equals(child, StringComparison.OrdinalIgnoreCase) ||
            child.StartsWith(parent + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);
    }

    private void ValidateDataDeletion(string name, string target, bool cache)
    {
        var protectedDirectories = new[] { Path.GetPathRoot(target)!, directory, _dataDirectory,
            Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData) };
        if (protectedDirectories.Where(x => !string.IsNullOrEmpty(x)).Any(x => ContainsPath(target, x)) ||
            ContainsPath(target, ProfileDirectory(name)) ||
            (ContainsPath(directory, target) && !ContainsPath(ProfileDirectory(name), target)) ||
            target.StartsWith(@"\\", StringComparison.Ordinal) ||
            ContainsPath(Environment.GetFolderPath(Environment.SpecialFolder.Windows), target))
            throw new InvalidOperationException("账户资料目录不安全，无法删除。");
        // Refuse links/junctions, including those in ancestors, before a recursive removal.
        for (var current = new DirectoryInfo(target); current is not null; current = current.Parent)
            if (current.Exists && (current.Attributes & FileAttributes.ReparsePoint) != 0)
                throw new InvalidOperationException("账户资料目录不安全，无法删除。");
        var caches = new List<string>();
        foreach (var profile in List())
        {
            caches.Add(GetCacheDirectory(profile));
            if (!cache && profile.Equals(name, StringComparison.OrdinalIgnoreCase)) continue;
            var otherCookies = GetCookiesDirectory(profile);
            if (ContainsPath(target, otherCookies) || ContainsPath(otherCookies, target))
                throw new InvalidOperationException("资料目录被其他账户使用或与其他资料重叠，无法删除。");
        }
        if (!cache && caches.Any(path => ContainsPath(target, path) || ContainsPath(path, target)))
            throw new InvalidOperationException("Cookies 目录与缓存目录重叠，无法删除。");
    }

    private void ValidateProfileFolderDeletion(string name, string target, bool deleteCache)
    {
        var root = Path.GetFullPath(Path.Combine(directory, "Profiles"));
        var resolved = Path.GetFullPath(target);
        if (!ContainsPath(root, resolved) || resolved.Equals(root, StringComparison.OrdinalIgnoreCase) ||
            Directory.GetParent(resolved)?.FullName != root)
            throw new InvalidOperationException("配置文件夹包含共享资料或路径不安全，无法删除。");
        for (var current = new DirectoryInfo(resolved); current is not null; current = current.Parent)
            if (current.Exists && (current.Attributes & FileAttributes.ReparsePoint) != 0)
                throw new InvalidOperationException("配置文件夹包含共享资料或路径不安全，无法删除。");
        if (Directory.EnumerateFileSystemEntries(resolved, "*", new EnumerationOptions { RecurseSubdirectories = true, AttributesToSkip = 0 })
            .Any(path => (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0))
            throw new InvalidOperationException("配置文件夹包含共享资料或路径不安全，无法删除。");
        // User-selected data may live anywhere: never remove it implicitly with settings.
        foreach (var profile in List())
        {
            if (!File.Exists(SettingsPath(profile))) continue;
            try
            {
                using var document = JsonDocument.Parse(File.ReadAllText(SettingsPath(profile)));
                foreach (var property in new[] { "CacheDirectory", "CookiesDirectory", "ProgramDataDirectory" })
                {
                    if (profile.Equals(name, StringComparison.OrdinalIgnoreCase) &&
                        (property == "CookiesDirectory" || property == "CacheDirectory" && deleteCache)) continue;
                    if (document.RootElement.TryGetProperty(property, out var value) && !string.IsNullOrWhiteSpace(value.GetString()) &&
                        ContainsPath(resolved, value.GetString()!))
                        throw new InvalidOperationException("配置文件夹包含共享资料或路径不安全，无法删除。");
                }
            }
            catch (JsonException) { /* A damaged settings file can still be removed. */ }
        }
    }
}
