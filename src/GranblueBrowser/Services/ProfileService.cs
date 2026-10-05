using System.Text.Json;
using System.Text.Json.Serialization;
using GranblueBrowser.Models;

namespace GranblueBrowser.Services;

public enum ProfileRelocationMode { Move, New, Existing }

public sealed class ProfileService(string directory, string? dataDirectory = null)
{
    private sealed class ProfileLocation
    {
        public string? Directory { get; set; }
        public string? DisplayName { get; set; }
        public string? PendingDirectory { get; set; }
        public ProfileRelocationMode PendingMode { get; set; }
        public bool CookiesCoLocated { get; set; }
        public string? PendingCacheSource { get; set; }
        public string? PendingCacheTarget { get; set; }
    }

    private readonly string _dataDirectory = dataDirectory ?? Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Grancypher");
    private string ProfileRoot => Path.Combine(_dataDirectory, "Profiles");
    public const string DefaultProfile = "Default";
    private string StartupProfilePath => Path.Combine(_dataDirectory, "startup-profile.json");

    public string StartupProfileName
    {
        get
        {
            try
            {
                if (!File.Exists(StartupProfilePath)) return DefaultProfile;
                using var document = JsonDocument.Parse(File.ReadAllText(StartupProfilePath));
                var name = document.RootElement.GetProperty("Profile").GetString();
                if (name is not null && IsValidName(name))
                    return List().FirstOrDefault(profile => profile.Equals(name, StringComparison.OrdinalIgnoreCase)) ?? DefaultProfile;
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or KeyNotFoundException or InvalidOperationException) { }
            return DefaultProfile;
        }
    }

    private FileStream AcquireStartupLease()
    {
        var folder = Path.Combine(_dataDirectory, ".profile-locks");
        Directory.CreateDirectory(folder);
        return new FileStream(Path.Combine(folder, "startup-profile.lock"), FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
    }

    public void SetStartupProfile(string name)
    {
        name = ResolveName(name);
        using var registryLease = AcquireStartupLease();
        using var profileLease = AcquireLease(name); // Excludes concurrent profile deletion; active profiles are allowed.
        if (!List().Contains(name, StringComparer.OrdinalIgnoreCase)) throw new FileNotFoundException("账户配置不存在。");
        Directory.CreateDirectory(_dataDirectory);
        var temporary = StartupProfilePath + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            File.WriteAllText(temporary, JsonSerializer.Serialize(new { Profile = name }));
            File.Move(temporary, StartupProfilePath, true);
        }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
    }

    public string ResolveStartupProfile(IEnumerable<string> arguments)
    {
        var values = arguments.ToArray();
        for (var index = 0; index < values.Length - 1; index++)
        {
            if (!values[index].Equals("--profile", StringComparison.OrdinalIgnoreCase)) continue;
            var name = values[index + 1].Trim();
            return ResolveProfileArgument(name);
        }
        return StartupProfileName;
    }

    public string ResolveProfileArgument(string name)
    {
        name = ValidateDisplayName(name);
        var profiles = List();
        var identity = profiles.FirstOrDefault(profile => profile.Equals(name, StringComparison.OrdinalIgnoreCase));
        // Explicit generated identities remain usable when older labels are duplicated.
        if (identity is not null && (identity == DefaultProfile ||
            identity.StartsWith("Account_", StringComparison.OrdinalIgnoreCase) && Guid.TryParseExact(identity[8..], "N", out _))) return identity;
        var matches = profiles.Where(profile => MatchesDisplayName(profile, name)).ToArray();
        if (matches.Length > 1)
            throw new InvalidOperationException("存在多个同名配置，请在用户配置管理中改名，或使用配置固定标识启动。");
        if (matches.Length == 1) return matches[0];
        return identity ?? ResolveName(name);
    }

    private bool MatchesProfileName(string profile, string name)
    {
        if (profile.Equals(name, StringComparison.OrdinalIgnoreCase)) return true;
        return MatchesDisplayName(profile, name);
    }

    private bool MatchesDisplayName(string profile, string name)
    {
        var label = ReadLocation(profile).DisplayName;
        if (label is not null) return label.Trim().Equals(name, StringComparison.OrdinalIgnoreCase);
        return profile == DefaultProfile ? Enum.GetValues<AppLanguage>().Any(language =>
            LocalizationService.Translate("默认配置", language).Equals(name, StringComparison.OrdinalIgnoreCase)) :
            profile.Equals(name, StringComparison.OrdinalIgnoreCase);
    }

    private void EnsureUniqueDisplayName(string label, string? except = null)
    {
        if (List().Any(profile => !profile.Equals(except, StringComparison.OrdinalIgnoreCase) && MatchesProfileName(profile, label)))
            throw new InvalidOperationException("该账户配置已存在。");
    }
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
        }
        var profileRoot = ProfileRoot;
        if (Directory.Exists(profileRoot))
        {
            var mappedDirectories = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var locationFile in Directory.EnumerateFiles(profileRoot, "*.location.json"))
            {
                var profileName = Path.GetFileName(locationFile)[..^".location.json".Length];
                if (!IsValidName(profileName)) continue;
                var mappedDirectory = ReadLocation(profileName).Directory;
                if (mappedDirectory is not null) mappedDirectories.Add(Path.GetFullPath(mappedDirectory));
                mappedDirectory ??= Path.Combine(profileRoot, profileName);
                if (File.Exists(Path.Combine(mappedDirectory, "settings.json")) &&
                    !names.Contains(profileName, StringComparer.OrdinalIgnoreCase)) names.Add(profileName);
            }
            foreach (var path in Directory.EnumerateDirectories(profileRoot))
            {
                // A relocated folder is owned by its stable profile identifier,
                // not by whichever label happens to be its directory name.
                if (mappedDirectories.Contains(Path.GetFullPath(path))) continue;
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

    public string ProfileDirectory(string name)
    {
        name = ResolveName(name);
        var location = ReadLocation(name);
        return string.IsNullOrWhiteSpace(location.Directory)
            ? Path.Combine(ProfileRoot, name) : Path.GetFullPath(location.Directory);
    }

    private string LocationPath(string name) => Path.Combine(ProfileRoot, name + ".location.json");

    public string? DisplayName(string name) => ReadLocation(ResolveName(name)).DisplayName;

    public void Rename(string name, string displayName)
    {
        name = ResolveName(name);
        displayName = ValidateDisplayName(displayName);
        using var registryLease = AcquireStartupLease();
        using var profileLease = AcquireLease(name);
        EnsureUniqueDisplayName(displayName, name);
        RenameCore(name, displayName);
    }

    private void RenameCore(string name, string displayName)
    {
        var location = ReadLocation(name);
        location.DisplayName = displayName;
        // Labels do not change the identity used by processes, leases or folders.
        WriteLocation(name, location);
    }

    private static string ValidateDisplayName(string displayName)
    {
        displayName = displayName.Trim();
        if (displayName.Length is < 1 or > 48 || displayName.Any(char.IsControl))
            throw new ArgumentException("用户配置名须为 1–48 个字符，不能包含控制字符。");
        return displayName;
    }

    public string CreateNamedProfile(string displayName, AppLanguage language)
    {
        displayName = ValidateDisplayName(displayName);
        using var registryLease = AcquireStartupLease();
        EnsureUniqueDisplayName(displayName);
        var identity = "Account_" + Guid.NewGuid().ToString("N");
        CreateCore(identity, language);
        RenameCore(identity, displayName);
        return identity;
    }

    public static AppSettings ValidateExistingConfiguration(string folder)
    {
        try
        {
            var json = File.ReadAllText(Path.Combine(folder, "settings.json"));
            using var document = JsonDocument.Parse(json);
            var properties = typeof(AppSettings).GetProperties().Where(p => p.CanWrite).ToDictionary(p => p.Name);
            if (document.RootElement.ValueKind != JsonValueKind.Object ||
                !document.RootElement.EnumerateObject().Any(p => properties.ContainsKey(p.Name)))
                throw new JsonException();
            foreach (var property in document.RootElement.EnumerateObject())
                if (properties.TryGetValue(property.Name, out var info) &&
                    property.Value.ValueKind == JsonValueKind.Null && Nullable.GetUnderlyingType(info.PropertyType) is null)
                    throw new JsonException();
            var settings = JsonSerializer.Deserialize<AppSettings>(json, new JsonSerializerOptions
            { Converters = { new JsonStringEnumConverter() } }) ?? throw new JsonException();
            foreach (var property in properties.Values.Where(p => p.PropertyType.IsEnum))
                if (!Enum.IsDefined(property.PropertyType, property.GetValue(settings)!)) throw new JsonException();
            SettingsService.Normalize(settings);
            return settings;
        }
        catch (Exception ex) when (ex is JsonException or ArgumentException or NullReferenceException)
        {
            throw new ArgumentException("所选目录的用户配置文件无效。", nameof(folder), ex);
        }
    }

    private ProfileLocation ReadLocation(string name)
    {
        var path = LocationPath(name);
        return File.Exists(path)
            ? JsonSerializer.Deserialize<ProfileLocation>(File.ReadAllText(path)) ?? new ProfileLocation()
            : new ProfileLocation();
    }

    private void WriteLocation(string name, ProfileLocation location)
    {
        var path = LocationPath(name);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var temporary = path + ".tmp";
        File.WriteAllText(temporary, JsonSerializer.Serialize(location));
        File.Move(temporary, path, true);
    }

    public void ScheduleRelocation(string name, string selectedDirectory, ProfileRelocationMode mode = ProfileRelocationMode.Move)
    {
        name = ResolveName(name);
        var source = Path.GetFullPath(ProfileDirectory(name));
        var target = Path.GetFullPath(selectedDirectory);
        if (mode == ProfileRelocationMode.Move && ContainsPath(source, GetCacheDirectory(name)))
            throw new ArgumentException("当前缓存位于配置目录内，请先将缓存改到独立目录。");
        if (source.Equals(target, StringComparison.OrdinalIgnoreCase))
        {
            var existing = ReadLocation(name);
            if (existing.PendingDirectory is not null) { existing.PendingDirectory = null; WriteLocation(name, existing); }
            return;
        }
        if (!Path.IsPathFullyQualified(target) || target.StartsWith(@"\\", StringComparison.Ordinal) ||
            ContainsPath(source, target) || ContainsPath(target, source) ||
            ContainsPath(target, directory))
            throw new ArgumentException("不能选择程序根目录或其父目录，也不能让新旧配置目录互相包含。");
        var targetSettings = Path.Combine(target, "settings.json");
        if (mode == ProfileRelocationMode.Existing)
        {
            if (!File.Exists(targetSettings)) throw new ArgumentException("所选目录中没有用户配置文件。", nameof(selectedDirectory));
            ValidateExistingConfiguration(target);
        }
        else if (Directory.Exists(target) && Directory.EnumerateFileSystemEntries(target).Any())
            throw new ArgumentException("请选择空文件夹，避免覆盖已有资料。");
        try { EnsureNoLinkedAncestor(target); }
        catch (IOException) { throw new ArgumentException("不能使用链接或重定向的文件夹。"); }
        // Choosing another existing account is allowed. Preserve its identity in
        // the registry so a second reference does not hide it from the menu.
        if (mode == ProfileRelocationMode.Existing)
            foreach (var owner in List().Where(other => !other.Equals(name, StringComparison.OrdinalIgnoreCase)).ToArray())
                if (ProfileDirectory(owner).Equals(target, StringComparison.OrdinalIgnoreCase))
                    WriteLocation(owner, ReadLocation(owner));
        var location = ReadLocation(name);
        location.PendingDirectory = target;
        location.PendingMode = mode;
        WriteLocation(name, location);
    }

    public string? PendingRelocation(string name) => ReadLocation(ResolveName(name)).PendingDirectory;
    public ProfileRelocationMode? PendingRelocationMode(string name)
    {
        var location = ReadLocation(ResolveName(name));
        return location.PendingDirectory is null ? null : location.PendingMode;
    }
    public bool UsesCoLocatedCookies(string name) => ReadLocation(ResolveName(name)).CookiesCoLocated;

    public void EnsureCoLocatedCookies(string name, string configuredCookies)
    {
        name = ResolveName(name);
        var location = ReadLocation(name);
        if (location.CookiesCoLocated) return;
        using var lease = AcquireLease(name, exclusive: true);
        var target = Path.Combine(ProfileDirectory(name), "WebView2");
        var source = Path.GetFullPath(configuredCookies);
        if (!source.Equals(target, StringComparison.OrdinalIgnoreCase) && Directory.Exists(source))
        {
            ValidateDataDeletion(name, source, cache: false);
            EnsureNoLinkedAncestor(target);
            // Never merge two existing logins or overwrite an unrelated profile.
            if (Directory.Exists(target) && Directory.EnumerateFileSystemEntries(target).Any())
                throw new IOException("配置目录已有 Cookies 资料，无法自动合并，请先检查两个目录。");
            CopyDirectory(source, target);
            // Keep the old source intact. Only switch after the copy succeeds.
        }
        var settingsPath = Path.Combine(ProfileDirectory(name), "settings.json");
        if (File.Exists(settingsPath))
        {
            var settings = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(settingsPath))!.AsObject();
            settings["CookiesDirectory"] = target;
            var temporary = settingsPath + ".cookies-migration.tmp";
            File.WriteAllText(temporary, settings.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
            File.Move(temporary, settingsPath, true);
        }
        location.CookiesCoLocated = true;
        WriteLocation(name, location);
    }

    public void ScheduleCacheCopy(string name, string source, string target)
    {
        name = ResolveName(name);
        source = Path.GetFullPath(source);
        target = Path.GetFullPath(target);
        var location = ReadLocation(name);
        if (location.PendingDirectory is { } futureProfile &&
            (ContainsPath(futureProfile, target) || ContainsPath(target, futureProfile)))
            throw new ArgumentException("用户配置目录与缓存目录不能重叠。");
        if (source.Equals(target, StringComparison.OrdinalIgnoreCase))
        {
            location.PendingCacheSource = location.PendingCacheTarget = null;
            WriteLocation(name, location);
            return;
        }
        if (ContainsPath(source, target) || ContainsPath(target, source) ||
            ContainsPath(ProfileDirectory(name), target) || ContainsPath(target, ProfileDirectory(name)) ||
            target.StartsWith(@"\\", StringComparison.Ordinal))
            throw new ArgumentException("缓存目录不能与原缓存或当前配置目录重叠。");
        EnsureNoLinkedAncestor(target);
        foreach (var profile in List())
        {
            var profileDirectory = ProfileDirectory(profile);
            if (!profile.Equals(name, StringComparison.OrdinalIgnoreCase) &&
                (ContainsPath(target, profileDirectory) || ContainsPath(profileDirectory, target)))
                throw new ArgumentException("目标文件夹与其他账户或缓存目录重叠。");
            var cookies = GetCookiesDirectory(profile);
            if (ContainsPath(target, cookies) || ContainsPath(cookies, target))
                throw new ArgumentException("缓存目录不能与 Cookies 目录重叠。");
        }
        location.PendingCacheSource = source;
        location.PendingCacheTarget = target;
        WriteLocation(name, location);
    }

    public void CancelCacheCopy(string name)
    {
        name = ResolveName(name);
        var location = ReadLocation(name);
        if (location.PendingCacheSource is null && location.PendingCacheTarget is null) return;
        location.PendingCacheSource = location.PendingCacheTarget = null;
        WriteLocation(name, location);
    }

    public bool TryCompletePendingCacheCopy(string name, Action<int, int>? progress = null)
    {
        name = ResolveName(name);
        var location = ReadLocation(name);
        if (location.PendingCacheSource is null || location.PendingCacheTarget is null) return false;
        using var lease = AcquireLease(name, exclusive: true);
        foreach (var other in List().Where(other => !other.Equals(name, StringComparison.OrdinalIgnoreCase)))
            if (GetCacheDirectory(other).Equals(location.PendingCacheSource, StringComparison.OrdinalIgnoreCase) && IsInUse(other))
                throw new IOException("共享缓存仍被其他账户使用，稍后重启将继续复制。");
        if (Directory.Exists(location.PendingCacheSource))
            CopyDirectory(location.PendingCacheSource, location.PendingCacheTarget, overwrite: false, progress: progress);
        else
        {
            EnsureNoLinkedAncestor(location.PendingCacheTarget);
            Directory.CreateDirectory(location.PendingCacheTarget);
        }
        var settingsPath = SettingsPath(name);
        var settings = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(settingsPath))!.AsObject();
        settings["CacheDirectory"] = location.PendingCacheTarget;
        var temporary = settingsPath + ".cache-migration.tmp";
        File.WriteAllText(temporary, settings.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
        File.Move(temporary, settingsPath, true);
        location.PendingCacheSource = location.PendingCacheTarget = null;
        WriteLocation(name, location);
        return true;
    }

    public bool TryCompletePendingRelocation(string name, Action<int, int>? progress = null)
    {
        name = ResolveName(name);
        var location = ReadLocation(name);
        if (string.IsNullOrWhiteSpace(location.PendingDirectory)) return false;
        // An active instance must keep using the original profile until every instance exits.
        using var lease = AcquireLease(name, exclusive: true);
        var source = ProfileDirectory(name);
        var target = location.PendingDirectory;
        EnsureNoLinkedAncestor(source);
        EnsureNoLinkedAncestor(target);
        if (location.PendingMode == ProfileRelocationMode.Existing)
        {
            var existingSettings = Path.Combine(target, "settings.json");
            if (!File.Exists(existingSettings)) throw new IOException("所选目录中没有用户配置文件。");
            ValidateExistingConfiguration(target);
            location.Directory = target;
            location.PendingDirectory = null;
            location.CookiesCoLocated = true;
            WriteLocation(name, location);
            return true;
        }
        if (location.PendingMode == ProfileRelocationMode.New)
        {
            if (Directory.Exists(target) && Directory.EnumerateFileSystemEntries(target).Any())
                throw new IOException("目标配置文件夹不再为空，请重新选择位置。");
            var language = AppLanguage.SimplifiedChinese;
            if (File.Exists(SettingsPath(name)))
            {
                using var oldSettings = JsonDocument.Parse(File.ReadAllText(SettingsPath(name)));
                if (oldSettings.RootElement.TryGetProperty("Language", out var value) &&
                    Enum.TryParse<AppLanguage>(value.ToString(), out var savedLanguage)) language = savedLanguage;
            }
            Directory.CreateDirectory(target);
            var options = new JsonSerializerOptions { WriteIndented = true, Converters = { new JsonStringEnumConverter() } };
            var freshSettings = new AppSettings
            { Language = language, CookiesDirectory = Path.Combine(target, "WebView2") };
            using (var stream = new FileStream(Path.Combine(target, "bookmarks.json"), FileMode.CreateNew, FileAccess.Write, FileShare.None))
                JsonSerializer.Serialize(stream, freshSettings.Bookmarks, options);
            using (var stream = new FileStream(Path.Combine(target, "settings.json"), FileMode.CreateNew, FileAccess.Write, FileShare.None))
                JsonSerializer.Serialize(stream, SettingsService.CreateSettingsDocument(freshSettings), options);
            location.Directory = target;
            location.PendingDirectory = null;
            location.CookiesCoLocated = true;
            WriteLocation(name, location);
            return true;
        }
        const string markerName = ".grancypher-relocation-in-progress";
        var marker = Path.Combine(target, markerName);
        if (!Directory.Exists(source) && File.Exists(marker) && File.Exists(Path.Combine(target, "settings.json")))
        {
            location.Directory = target;
            location.PendingDirectory = null;
            location.CookiesCoLocated = true;
            WriteLocation(name, location);
            File.Delete(marker);
            return true;
        }
        if (Directory.Exists(target) && Directory.EnumerateFileSystemEntries(target).Any() && !File.Exists(marker))
            throw new IOException("目标配置文件夹不再为空，请重新选择位置。");
        var sourceCookies = GetCookiesDirectory(name);
        var targetCookies = Path.Combine(target, "WebView2");
        var sourceCache = GetCacheDirectory(name);
        if (ContainsPath(source, sourceCache))
            throw new IOException("当前缓存位于配置目录内，请先将缓存改到独立目录。");
        if (ContainsPath(target, sourceCache) || ContainsPath(sourceCache, target))
            throw new IOException("新配置目录与缓存目录重叠。");
        ValidateProfileFolderDeletion(name, source, deleteCache: false);
        var separateCookies = !ContainsPath(source, sourceCookies) && Directory.Exists(sourceCookies);
        if (separateCookies) ValidateDataDeletion(name, sourceCookies, cache: false);
        Directory.CreateDirectory(target);
        if (!File.Exists(marker)) File.WriteAllText(marker, name);
        CopyDirectory(source, target, progress: progress);
        if (separateCookies)
            CopyDirectory(sourceCookies, targetCookies, progress: progress);
        var settingsPath = Path.Combine(target, "settings.json");
        var settings = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(settingsPath))!.AsObject();
        settings["CookiesDirectory"] = targetCookies;
        settings["ProgramDataDirectory"] = "";
        var temporary = settingsPath + ".relocation.tmp";
        File.WriteAllText(temporary, settings.ToJsonString(new JsonSerializerOptions { WriteIndented = true }));
        File.Move(temporary, settingsPath, true);
        if (separateCookies && Directory.Exists(sourceCookies)) Directory.Delete(sourceCookies, recursive: true);
        Directory.Delete(source, recursive: true);
        location.Directory = target;
        location.PendingDirectory = null;
        location.CookiesCoLocated = true;
        WriteLocation(name, location);
        File.Delete(marker);
        return true;
    }

    private static void CopyDirectory(string source, string target, bool overwrite = true,
        Action<int, int>? progress = null)
    {
        EnsureNoLinkedAncestor(source);
        EnsureNoLinkedAncestor(target);
        if (!Directory.Exists(source)) throw new DirectoryNotFoundException(source);
        foreach (var path in Directory.EnumerateFileSystemEntries(source, "*", new EnumerationOptions { RecurseSubdirectories = true, AttributesToSkip = 0 }))
            if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
                throw new IOException("配置文件夹含有链接，无法自动迁移。");
        if (Directory.Exists(target))
            foreach (var path in Directory.EnumerateFileSystemEntries(target, "*", new EnumerationOptions { RecurseSubdirectories = true, AttributesToSkip = 0 }))
                if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
                    throw new IOException("目标目录含有链接，无法安全复制。");
        Directory.CreateDirectory(target);
        foreach (var subdirectory in Directory.EnumerateDirectories(source, "*", SearchOption.AllDirectories))
            Directory.CreateDirectory(Path.Combine(target, Path.GetRelativePath(source, subdirectory)));
        var files = Directory.EnumerateFiles(source, "*", SearchOption.AllDirectories).ToArray();
        progress?.Invoke(0, files.Length);
        for (var index = 0; index < files.Length; index++)
        {
            var file = files[index];
            var destination = Path.Combine(target, Path.GetRelativePath(source, file));
            if (overwrite || !File.Exists(destination)) File.Copy(file, destination, overwrite);
            progress?.Invoke(index + 1, files.Length);
        }
    }

    private static void EnsureNoLinkedAncestor(string path)
    {
        for (var current = new DirectoryInfo(path); current is not null; current = current.Parent)
            if (current.Exists && (current.Attributes & FileAttributes.ReparsePoint) != 0)
                throw new IOException("不能使用链接或重定向的文件夹。");
    }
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
        var lockDirectory = Path.Combine(_dataDirectory, ".profile-locks");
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
        using var registryLease = AcquireStartupLease();
        EnsureUniqueDisplayName(name);
        CreateCore(name, language);
    }

    private void CreateCore(string name, AppLanguage language)
    {
        if (List().Contains(name, StringComparer.OrdinalIgnoreCase)) throw new InvalidOperationException("该账户配置已存在。");
        using var lease = AcquireLease(name, exclusive: true);
        var options = new JsonSerializerOptions { WriteIndented = true, Converters = { new JsonStringEnumConverter() } };
        var settings = new AppSettings
        {
            Language = language,
            CookiesDirectory = Path.Combine(ProfileDirectory(name), "WebView2")
        };
        var json = SettingsService.CreateSettingsDocument(settings).ToJsonString(options);
        Directory.CreateDirectory(ProfileDirectory(name));
        using (var bookmarks = new FileStream(Path.Combine(ProfileDirectory(name), "bookmarks.json"), FileMode.CreateNew, FileAccess.Write, FileShare.None))
            JsonSerializer.Serialize(bookmarks, settings.Bookmarks, options);
        // Never clone Cookies paths or login state from the currently active account.
        using var stream = new FileStream(SettingsPath(name), FileMode.CreateNew, FileAccess.Write, FileShare.None);
        using var writer = new StreamWriter(stream);
        writer.Write(json);
    }

    public string GetCookiesDirectory(string name)
    {
        name = ResolveName(name);
        if (UsesCoLocatedCookies(name)) return Path.Combine(ProfileDirectory(name), "WebView2");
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
        using var registryLease = AcquireStartupLease();
        if (name == DefaultProfile || name.Equals(StartupProfileName, StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("默认配置不能删除。");
        MigrateLegacyProfile(name);
        using var lease = AcquireLease(name, exclusive: true);
        var source = SettingsPath(name);
        if (!File.Exists(source)) throw new FileNotFoundException("账户配置不存在。");
        var profileDirectory = ProfileDirectory(name);
        ValidateProfileFolderDeletion(name, profileDirectory, deleteCache);
        var originalDirectory = Path.Combine(ProfileRoot, name);
        if (!originalDirectory.Equals(profileDirectory, StringComparison.OrdinalIgnoreCase) && Directory.Exists(originalDirectory))
            ValidateProfileFolderDeletion(name, originalDirectory, deleteCache);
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
        if (!originalDirectory.Equals(profileDirectory, StringComparison.OrdinalIgnoreCase) && Directory.Exists(originalDirectory))
            Directory.Delete(originalDirectory, recursive: true);
        var locationPath = LocationPath(name);
        if (File.Exists(locationPath)) File.Delete(locationPath);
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
        var root = Path.GetFullPath(ProfileRoot);
        var resolved = Path.GetFullPath(target);
        var registeredExternal = ReadLocation(name).Directory;
        var isExternal = registeredExternal is not null &&
            resolved.Equals(Path.GetFullPath(registeredExternal), StringComparison.OrdinalIgnoreCase) &&
            !ContainsPath(resolved, directory) && !ContainsPath(resolved, _dataDirectory);
        if (!isExternal && (!ContainsPath(root, resolved) || resolved.Equals(root, StringComparison.OrdinalIgnoreCase) ||
            Directory.GetParent(resolved)?.FullName != root))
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
