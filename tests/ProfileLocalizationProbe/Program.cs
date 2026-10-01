using System.Diagnostics;
using System.Reflection;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Xml.Linq;
using GranblueBrowser.Models;
using GranblueBrowser.Services;

if (args is ["--lease", var leaseDirectory])
{
    using var lease = new ProfileService(leaseDirectory).AcquireLease("测试账户");
    Console.WriteLine("ready");
    Console.ReadLine();
    return;
}

static void Check(bool condition, string description)
{
    if (!condition) throw new InvalidOperationException(description);
    Console.WriteLine("PASS: " + description);
}
static void Reject(Action action, string description)
{
    try { action(); }
    catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or IOException)
    { Console.WriteLine("PASS: " + description); return; }
    throw new InvalidOperationException(description);
}

var testDirectory = Path.Combine(Path.GetTempPath(), "Grancypher-profile-probe-" + Guid.NewGuid().ToString("N"));
Directory.CreateDirectory(testDirectory);
var configurationDirectory = Path.Combine(testDirectory, "app");
var dataDirectory = Path.Combine(testDirectory, "data");
var profiles = new ProfileService(configurationDirectory, dataDirectory);
Check(profiles.List().SequenceEqual(new[] { "Default" }), "default profile always listed");
Reject(() => profiles.Delete("default"), "default protected case-insensitively");
foreach (var invalid in new[] { "", "../outside", "a.b", "a/b", "a\\b", "CON", "NUL", new string('x', 49) })
    Reject(() => profiles.Create(invalid, AppLanguage.English), "reject invalid name: " + invalid);
profiles.Create("测试账户", AppLanguage.Japanese);
using (var document = JsonDocument.Parse(File.ReadAllText(profiles.SettingsPath("测试账户"))))
{
    Check(document.RootElement.GetProperty("CookiesDirectory").GetString() == Path.Combine(profiles.ProfileDirectory("测试账户"), "WebView2"), "new Cookies stored beside account settings");
    Check(document.RootElement.GetProperty("CacheDirectory").GetString() == "", "new profile uses default shared cache");
    Check(document.RootElement.GetProperty("Language").GetString() == "Japanese", "new profile inherits UI language");
}
profiles.Create("Alpha", AppLanguage.English);
var tarouSizeSettings = new AppSettings();
tarouSizeSettings.TarouWindowSizes["/src/views/sidePanel/main.html"] = new PopupWindowSize { Width = 512, Height = 768 };
var tarouSizeRoundTrip = JsonSerializer.Deserialize<AppSettings>(JsonSerializer.Serialize(tarouSizeSettings))!;
Check(tarouSizeRoundTrip.TarouWindowSizes["/src/views/sidePanel/main.html"].Width == 512 &&
    tarouSizeRoundTrip.TarouWindowSizes["/src/views/sidePanel/main.html"].Height == 768, "Tarou window size survives settings serialization");
Check(new AppSettings().TarouWindowSizes.Count == 0, "Tarou window sizes are independent for new profiles");
Check(JsonSerializer.Deserialize<AppSettings>("{}")!.TarouWindowSizes.Count == 0, "older settings without Tarou dimensions remain compatible");
Check(profiles.SettingsPath("Alpha") == Path.Combine(configurationDirectory, "Profiles", "Alpha", "settings.json"), "settings stored in independent account folder");
File.WriteAllText(Path.Combine(configurationDirectory, "settings.Legacy.json"), "{\"Language\":\"English\",\"HomeUrl\":\"https://example.com/\"}");
profiles.MigrateLegacyProfile("Legacy");
Check(!File.Exists(Path.Combine(configurationDirectory, "settings.Legacy.json")) &&
    File.ReadAllText(profiles.SettingsPath("Legacy")).Contains("https://example.com/"), "legacy flat settings migrated without losing data");
Reject(() => profiles.Create("alpha", AppLanguage.English), "case-insensitive duplicates rejected");
Check(profiles.ResolveName("ALPHA") == "Alpha", "existing profile casing canonicalized");
using (var lease = profiles.AcquireLease("测试账户"))
using (var second = profiles.AcquireLease("测试账户"))
{
    Check(profiles.IsInUse("测试账户"), "multiple instances allowed and detected");
    Reject(() => profiles.Delete("测试账户"), "active profile cannot be removed");
}
var childStart = new ProcessStartInfo(Environment.ProcessPath!) { RedirectStandardInput = true, RedirectStandardOutput = true, UseShellExecute = false };
childStart.ArgumentList.Add("--lease");
childStart.ArgumentList.Add(configurationDirectory);
using (var child = Process.Start(childStart)!)
{
    try
    {
        Check(await child.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(15)) == "ready", "child acquired lease");
        Reject(() => profiles.Delete("测试账户"), "profile protected across processes");
    }
    finally { await child.StandardInput.WriteLineAsync("exit"); await child.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(15)); }
}
var cookiesDirectory = Path.Combine(testDirectory, "cookies");
Directory.CreateDirectory(cookiesDirectory);
File.WriteAllText(Path.Combine(cookiesDirectory, "sentinel"), "keep");
var keptCookies = profiles.GetCookiesDirectory("测试账户");
Directory.CreateDirectory(keptCookies);
File.WriteAllText(Path.Combine(keptCookies, "login"), "keep");
profiles.Delete("测试账户");
Check(!File.Exists(profiles.SettingsPath("测试账户")) && !profiles.List().Contains("测试账户"), "profile permanently removed from active list");
Check(!Directory.Exists(profiles.ProfileDirectory("测试账户")), "entire settings folder removed");
Check(!Directory.Exists(keptCookies), "Cookies removed with account without a separate option");
Check(File.Exists(Path.Combine(cookiesDirectory, "sentinel")), "deletion preserves unrelated data");
profiles.Create("RemoveCookies", AppLanguage.English);
var removedCookies = profiles.GetCookiesDirectory("RemoveCookies");
Directory.CreateDirectory(Path.Combine(removedCookies, "Default"));
File.WriteAllText(Path.Combine(removedCookies, "Default", "Cookies"), "test");
Directory.CreateDirectory(Path.Combine(dataDirectory, "Cache"));
File.WriteAllText(Path.Combine(dataDirectory, "Cache", "sentinel"), "keep cache");
profiles.Delete("RemoveCookies");
Check(!Directory.Exists(removedCookies), "selected account data directory fully removed");
Check(File.Exists(Path.Combine(dataDirectory, "Cache", "sentinel")), "shared cache preserved");
profiles.Create("Unsafe", AppLanguage.English);
File.WriteAllText(profiles.SettingsPath("Unsafe"), JsonSerializer.Serialize(new AppSettings { CookiesDirectory = Path.Combine(dataDirectory, "Cache") }));
Reject(() => profiles.Delete("Unsafe"), "cache-overlapping Cookies removal rejected");
Check(File.Exists(profiles.SettingsPath("Unsafe")), "failed Cookies validation retains settings");
File.WriteAllText(profiles.SettingsPath("Unsafe"), JsonSerializer.Serialize(new AppSettings { CookiesDirectory = configurationDirectory }));
Reject(() => profiles.Delete("Unsafe"), "app configuration directory protected");
File.WriteAllText(profiles.SettingsPath("Unsafe"), JsonSerializer.Serialize(new AppSettings { CookiesDirectory = profiles.GetCookiesDirectory("Alpha") }));
Reject(() => profiles.Delete("Unsafe"), "another profile's Cookies directory protected");
Check(File.Exists(profiles.SettingsPath("Unsafe")), "unsafe account cleanup rejected before settings removal");
profiles.Create("FolderWithCache", AppLanguage.English);
var nestedCache = Path.Combine(profiles.ProfileDirectory("FolderWithCache"), "cache");
Directory.CreateDirectory(nestedCache);
File.WriteAllText(profiles.SettingsPath("FolderWithCache"), JsonSerializer.Serialize(new AppSettings { CacheDirectory = nestedCache }));
Reject(() => profiles.Delete("FolderWithCache"), "settings-folder deletion cannot remove a configured cache directory");
profiles.Delete("FolderWithCache", deleteCache: true);
Check(!Directory.Exists(nestedCache), "exclusive cache inside account folder can be explicitly removed");
profiles.Create("Exclusive", AppLanguage.English);
var exclusiveCache = Path.Combine(dataDirectory, "ExclusiveCache");
Directory.CreateDirectory(exclusiveCache);
File.WriteAllText(Path.Combine(exclusiveCache, "sentinel"), "keep unless selected");
File.WriteAllText(profiles.SettingsPath("Exclusive"), JsonSerializer.Serialize(new AppSettings { CacheDirectory = exclusiveCache }));
Check(!profiles.IsCacheShared("Exclusive"), "exclusive cache detected");
Directory.CreateDirectory(profiles.ProfileDirectory("Default"));
File.WriteAllText(profiles.SettingsPath("Default"), JsonSerializer.Serialize(new AppSettings { CacheDirectory = exclusiveCache }));
Check(profiles.IsCacheShared("Exclusive"), "sharing with default profile detected");
Reject(() => profiles.Delete("Exclusive", deleteCache: true), "shared cache cannot be removed even if user selected deletion");
File.WriteAllText(profiles.SettingsPath("Default"), JsonSerializer.Serialize(new AppSettings()));
profiles.Delete("Exclusive");
Check(Directory.Exists(exclusiveCache), "unselected exclusive cache kept");
profiles.Create("ExclusiveDelete", AppLanguage.English);
File.WriteAllText(profiles.SettingsPath("ExclusiveDelete"), JsonSerializer.Serialize(new AppSettings { CacheDirectory = exclusiveCache }));
profiles.Delete("ExclusiveDelete", deleteCache: true);
Check(!Directory.Exists(exclusiveCache), "selected exclusive cache removed");

profiles.Create("MoveMe", AppLanguage.English);
var originalProfileFolder = profiles.ProfileDirectory("MoveMe");
var originalCookiesFolder = profiles.GetCookiesDirectory("MoveMe");
Directory.CreateDirectory(originalCookiesFolder);
File.WriteAllText(Path.Combine(originalCookiesFolder, "login-probe"), "retained");
var movedProfileFolder = Path.Combine(testDirectory, "moved-profile");
Directory.CreateDirectory(movedProfileFolder);
profiles.ScheduleRelocation("MoveMe", movedProfileFolder);
Check(profiles.ProfileDirectory("MoveMe") == originalProfileFolder &&
    profiles.PendingRelocation("MoveMe") == movedProfileFolder, "profile location changes only after restart migration");
using (profiles.AcquireLease("MoveMe"))
    Reject(() => profiles.TryCompletePendingRelocation("MoveMe"), "active browser prevents profile copying");
Check(profiles.TryCompletePendingRelocation("MoveMe"), "profile relocation completes without active WebView");
Check(profiles.ProfileDirectory("MoveMe") == movedProfileFolder &&
    File.Exists(Path.Combine(movedProfileFolder, "settings.json")) &&
    File.ReadAllText(Path.Combine(movedProfileFolder, "WebView2", "login-probe")) == "retained" &&
    profiles.GetCookiesDirectory("MoveMe") == Path.Combine(movedProfileFolder, "WebView2") &&
    !Directory.Exists(originalProfileFolder),
    "settings and Cookies move together into the chosen folder");
var movedCacheFolder = Path.Combine(testDirectory, "moved-cache");
profiles.ScheduleCacheCopy("MoveMe", Path.Combine(dataDirectory, "Cache"), movedCacheFolder);
using (profiles.AcquireLease("MoveMe"))
    Reject(() => profiles.TryCompletePendingCacheCopy("MoveMe"), "active browser prevents cache copying");
var cacheProgress = 0;
Check(profiles.TryCompletePendingCacheCopy("MoveMe", (done, total) => cacheProgress = done), "cache copy completes");
Check(cacheProgress > 0 && File.ReadAllText(Path.Combine(movedCacheFolder, "sentinel")) == "keep cache" &&
    profiles.GetCacheDirectory("MoveMe") == movedCacheFolder &&
    File.Exists(Path.Combine(dataDirectory, "Cache", "sentinel")), "cache copy reports progress and keeps shared source");
profiles.Delete("MoveMe");
Check(!Directory.Exists(movedProfileFolder) && !Directory.Exists(originalProfileFolder) &&
    !profiles.List().Contains("MoveMe") && Directory.Exists(movedCacheFolder),
    "deleting relocated account removes profile and preserves cache");

profiles.Create("ExistingChoice", AppLanguage.English);
var priorExistingFolder = profiles.ProfileDirectory("ExistingChoice");
var existingChoiceFolder = Path.Combine(testDirectory, "existing-choice");
Directory.CreateDirectory(Path.Combine(existingChoiceFolder, "WebView2"));
File.WriteAllText(Path.Combine(existingChoiceFolder, "settings.json"),
    JsonSerializer.Serialize(new AppSettings { HomeUrl = "https://example.com/existing" }));
File.WriteAllText(Path.Combine(existingChoiceFolder, "WebView2", "login-probe"), "existing-cookie");
profiles.ScheduleRelocation("ExistingChoice", existingChoiceFolder, ProfileRelocationMode.Existing);
Check(profiles.PendingRelocationMode("ExistingChoice") == ProfileRelocationMode.Existing &&
    profiles.TryCompletePendingRelocation("ExistingChoice"), "existing folder selected without copying old profile");
var existingService = new SettingsService(profiles.ProfileDirectory("ExistingChoice"));
await existingService.LoadAsync();
Check(existingService.Current.HomeUrl == "https://example.com/existing" &&
    profiles.GetCookiesDirectory("ExistingChoice") == Path.Combine(existingChoiceFolder, "WebView2") &&
    File.ReadAllText(Path.Combine(existingChoiceFolder, "WebView2", "login-probe")) == "existing-cookie" &&
    File.Exists(Path.Combine(priorExistingFolder, "settings.json")),
    "existing user configuration and co-located cookies are preserved");
Directory.Delete(priorExistingFolder, recursive: true);
Check(profiles.List().Contains("ExistingChoice"), "externally mapped profile listed without original folder");

profiles.Create("NewChoice", AppLanguage.Japanese);
var newChoiceFolder = Path.Combine(testDirectory, "new-choice");
profiles.ScheduleRelocation("NewChoice", newChoiceFolder, ProfileRelocationMode.New);
Check(profiles.PendingRelocationMode("NewChoice") == ProfileRelocationMode.New &&
    profiles.TryCompletePendingRelocation("NewChoice"), "empty folder creates new configuration");
var newService = new SettingsService(profiles.ProfileDirectory("NewChoice"));
await newService.LoadAsync();
Check(newService.Current.Language == AppLanguage.Japanese &&
    profiles.GetCookiesDirectory("NewChoice") == Path.Combine(newChoiceFolder, "WebView2") &&
    !Directory.Exists(Path.Combine(newChoiceFolder, "WebView2")),
    "new profile retains UI language but does not import cookies");

var backupProfileFolder = Path.Combine(testDirectory, "backup-profile");
var backupService = new SettingsService(backupProfileFolder);
await backupService.LoadAsync();
backupService.Current.CookiesDirectory = Path.Combine(backupProfileFolder, "WebView2");
backupService.Current.HomeUrl = "https://example.com/original";
await backupService.SaveAsync();
var backupPath = Path.Combine(testDirectory, "user-profile-backup.json");
await backupService.ExportSettingsAsync(backupPath);
var backupNode = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(backupPath))!.AsObject();
Check(!backupNode.ContainsKey("CookiesDirectory") && !backupNode.ContainsKey("Bookmarks") &&
    !backupNode.ContainsKey("ProgramDataDirectory"), "profile backup omits Cookies location and bookmarks");
backupNode["CookiesDirectory"] = Path.Combine(testDirectory, "another-account", "WebView2");
backupNode["HomeUrl"] = "https://example.com/restored";
File.WriteAllText(backupPath, backupNode.ToJsonString());
await backupService.ImportSettingsAsync(backupPath);
Check(backupService.SettingsPath == Path.Combine(backupProfileFolder, "settings.json") &&
    backupService.Current.CookiesDirectory == Path.Combine(backupProfileFolder, "WebView2") &&
    backupService.Current.HomeUrl == "https://example.com/restored" &&
    backupService.Current.Bookmarks.Count > 0,
    "restoring profile overwrites current settings while retaining path, Cookies and bookmarks");

var debugFolder = Path.Combine(testDirectory, "debug-profile");
Check(!DebugLogService.IsEnabled(debugFolder), "debug logging starts disabled");
DebugLogService.Enable(debugFolder);
DebugLogService.Write(debugFolder, "first session");
Check(DebugLogService.IsEnabled(debugFolder) &&
    File.ReadAllText(DebugLogService.FilePath(debugFolder)).Contains("first session"),
    "enabled debug mode writes to persistent profile log");
DebugLogService.Write(debugFolder, "second session");
var debugFile = DebugLogService.Disable(debugFolder);
DebugLogService.Write(debugFolder, "should not be recorded");
Check(!DebugLogService.IsEnabled(debugFolder) && File.Exists(debugFile) &&
    File.ReadAllText(debugFile).Contains("second session") &&
    !File.ReadAllText(debugFile).Contains("should not be recorded"),
    "disabled debug mode stops recording and retains the log");

var strings = (Dictionary<string, string[]>)typeof(LocalizationService).GetField("Strings", BindingFlags.NonPublic | BindingFlags.Static)!.GetValue(null)!;
foreach (var (source, translations) in strings)
{
    Check(translations.Length == 3 && translations.All(x => !string.IsNullOrWhiteSpace(x)), "translation completeness: " + source);
    var placeholders = Regex.Matches(source, @"\{\d+}").Select(x => x.Value).Order().ToArray();
    foreach (var translated in translations)
        if (!placeholders.SequenceEqual(Regex.Matches(translated, @"\{\d+}").Select(x => x.Value).Order()))
            throw new InvalidOperationException("Placeholder mismatch: " + source);
    if (source.Contains("{0}"))
    {
        var message = string.Format(source, "我的账户 C:\\Data\\abc?x=1", "第二项");
        for (var index = 0; index < 3; index++)
            Check(LocalizationService.Translate(message, (AppLanguage)(index + 1)) == string.Format(translations[index], "我的账户 C:\\Data\\abc?x=1", "第二项"), "dynamic translation: " + source);
    }
}
foreach (var relative in new[] { "MainWindow.Profiles.cs", "Services/ProfileService.cs" })
{
    var code = File.ReadAllText(Path.Combine(args.FirstOrDefault() ?? Directory.GetCurrentDirectory(), "src", "GranblueBrowser", relative));
    foreach (Match literal in Regex.Matches(code, "\"([^\"\r\n]*[\\u4e00-\\u9fff][^\"\r\n]*)\""))
        Check(strings.ContainsKey(literal.Groups[1].Value), "account UI localization coverage: " + literal.Groups[1].Value);
}
Check(LocalizationService.Translate("自定义账户名字 / https://example.com", AppLanguage.English) == "自定义账户名字 / https://example.com", "unrecognized user content is preserved");
var workspace = args.FirstOrDefault() ?? Directory.GetCurrentDirectory();
foreach (var relative in new[] { "SettingsWindow.xaml", "WelcomeWindow.xaml", "MainWindow.xaml", "AboutWindow.xaml" })
{
    var document = XDocument.Load(Path.Combine(workspace, "src", "GranblueBrowser", relative));
    foreach (var attr in document.Descendants().Attributes().Where(a => a.Name.LocalName is "Text" or "Header" or "Content" or "PlaceholderText" or "ToolTipService.ToolTip"))
    {
        var value = attr.Value;
        if (!Regex.IsMatch(value, @"[\u4e00-\u9fff]") || value is "简体中文" or "繁體中文" or "日本語") continue;
Check(strings.ContainsKey(value), "XAML localization coverage: " + relative + ": " + value);
    }
}
Console.WriteLine("All profile and localization checks passed. Diagnostic files: " + testDirectory);

namespace GranblueBrowser.Services
{
    public static class AppServices
    {
        public static void Log(string message) => Console.WriteLine(message);
    }

    public static class ShortcutService
    {
        public static string Normalize(string gesture) => gesture;
    }
}
