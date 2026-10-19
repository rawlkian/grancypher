using System.Diagnostics;
using System.Reflection;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Xml.Linq;
using GranblueBrowser.Models;
using GranblueBrowser.Services;

if (args is ["--lease", var leaseDirectory, var leaseDataDirectory])
{
    using var lease = new ProfileService(leaseDirectory, leaseDataDirectory).AcquireLease("测试账户");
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
var runtimeLogProfile = Path.Combine(testDirectory, "runtime-log");
var runtimeSettings = Path.Combine(runtimeLogProfile, "settings.json");
Check(!new AppSettings().RuntimeLogEnabled && !RuntimeLogService.ReadEnabled(runtimeSettings), "application logging defaults off before settings exist");
RuntimeLogService.Write(runtimeLogProfile, false, "must not be written");
Check(!Directory.Exists(runtimeLogProfile), "disabled application logging creates no files or folders");
Directory.CreateDirectory(runtimeLogProfile);
foreach (var json in new[] { "{}", "{", "null", "{\"RuntimeLogEnabled\":false}", "{\"RuntimeLogEnabled\":\"true\"}" })
{
    File.WriteAllText(runtimeSettings, json);
    Check(!RuntimeLogService.ReadEnabled(runtimeSettings), "missing, invalid and disabled startup preferences never enable logging: " + json);
}
File.WriteAllText(runtimeSettings, "{\"RuntimeLogEnabled\":true}");
Check(RuntimeLogService.ReadEnabled(runtimeSettings), "explicit saved startup preference enables application logging");
RuntimeLogService.Write(runtimeLogProfile, true, "enabled entry");
var runtimeLogPath = RuntimeLogService.FilePath(runtimeLogProfile);
var keptLog = File.ReadAllText(runtimeLogPath);
RuntimeLogService.Write(runtimeLogProfile, false, "disabled entry");
Check(keptLog.Contains("enabled entry") && File.ReadAllText(runtimeLogPath) == keptLog, "disabling preserves existing logs without appending entries");
var configurationDirectory = Path.Combine(testDirectory, "app");
var optimizationCases = new[]
{
    (Json: "{}", Js: false, Resources: true),
    (Json: "{\"BackgroundCodeCacheCompatibilityEnabled\":false}", Js: false, Resources: true),
    (Json: "{\"BackgroundCodeCacheCompatibilityEnabled\":true}", Js: false, Resources: false),
    (Json: "{\"BackgroundCodeCacheCompatibilityEnabled\":true,\"BackgroundJsCacheOptimizationEnabled\":true,\"BackgroundResourceLoadingOptimizationEnabled\":true}", Js: true, Resources: true),
    (Json: "{\"BackgroundJsCacheOptimizationEnabled\":true,\"BackgroundResourceLoadingOptimizationEnabled\":false}", Js: true, Resources: false)
};
for (var i = 0; i < optimizationCases.Length; i++)
{
    var fixture = optimizationCases[i];
    var folder = Path.Combine(testDirectory, "browser-optimizations-" + i);
    Directory.CreateDirectory(folder);
    File.WriteAllText(Path.Combine(folder, "settings.json"), fixture.Json);
    var store = new SettingsService(folder);
    await store.LoadAsync();
    Check(store.Current.BackgroundJsCacheOptimizationEnabled == fixture.Js &&
          store.Current.BackgroundResourceLoadingOptimizationEnabled == fixture.Resources,
        "browser optimization defaults/migration/explicit values: " + i);
    await store.SaveAsync();
    var reloaded = new SettingsService(folder);
    await reloaded.LoadAsync();
    Check(reloaded.Current.BackgroundJsCacheOptimizationEnabled == fixture.Js &&
          reloaded.Current.BackgroundResourceLoadingOptimizationEnabled == fixture.Resources &&
          !File.ReadAllText(reloaded.SettingsPath).Contains("BackgroundCodeCacheCompatibilityEnabled"),
        "browser optimization migration persists once without legacy switch: " + i);
    var backup = Path.Combine(folder, "legacy-backup.json");
    File.WriteAllText(backup, "{\"BackupType\":\"Grancypher.Settings\",\"BackgroundCodeCacheCompatibilityEnabled\":true}");
    await store.ImportSettingsAsync(backup);
    Check(!store.Current.BackgroundJsCacheOptimizationEnabled && !store.Current.BackgroundResourceLoadingOptimizationEnabled,
        "importing a legacy compatibility backup keeps both paths disabled: " + i);
}
var dataDirectory = Path.Combine(testDirectory, "data");
Directory.CreateDirectory(configurationDirectory);
var profiles = new ProfileService(configurationDirectory, dataDirectory);
var startupData = Path.Combine(testDirectory, "startup-data");
var startupProfiles = new ProfileService(Path.Combine(testDirectory, "startup-app"), startupData);
Check(startupProfiles.StartupProfileName == ProfileService.DefaultProfile, "missing startup preference uses initial default");
var firstStartup = startupProfiles.CreateNamedProfile("启动配置 A", AppLanguage.SimplifiedChinese);
var secondStartup = startupProfiles.CreateNamedProfile("启动配置 B", AppLanguage.SimplifiedChinese);
var originalNames = startupProfiles.List().ToArray();
Check(startupProfiles.ResolveStartupProfile(["--profile", "  启动配置 A  "]) == firstStartup &&
    startupProfiles.ResolveStartupProfile(["--profile", "启动配置 b"]) == secondStartup &&
    startupProfiles.List().SequenceEqual(originalNames), "CLI display names with spaces and case differences resolve existing identities without creating profiles");
Check(!Directory.Exists(Path.Combine(startupData, "Profiles", "启动配置 A")), "display-name launch does not create a shadow directory");
Reject(() => startupProfiles.CreateNamedProfile(" 启动配置 a ", AppLanguage.English), "named creation rejects duplicate names after trimming and ignoring case");
Reject(() => startupProfiles.Rename(secondStartup, "启动配置 A"), "rename rejects another profile's display name");
Reject(() => startupProfiles.Rename(secondStartup, firstStartup), "rename rejects another profile's fixed identity");
Reject(() => startupProfiles.CreateNamedProfile("默认配置", AppLanguage.English), "initial translated display name cannot be duplicated");
startupProfiles.Rename(firstStartup, " 启动配置 a ");
Check(startupProfiles.DisplayName(firstStartup) == "启动配置 a", "same profile may keep its own name with normalized whitespace and casing");
var legacyName = "LegacyLaunch";
startupProfiles.Create(legacyName, AppLanguage.English);
startupProfiles.Rename(legacyName, "旧配置 / 游戏");
Check(startupProfiles.ResolveStartupProfile(["--profile", "旧配置 / 游戏"]) == legacyName &&
    startupProfiles.ResolveStartupProfile(["--profile", "legacylaunch"]) == legacyName,
    "renamed legacy profiles accept both display label and original launch identity");
Reject(() => startupProfiles.CreateNamedProfile("LegacyLaunch", AppLanguage.English), "creation cannot shadow a renamed legacy identity");
var testIdentity = startupProfiles.CreateNamedProfile("Test", AppLanguage.English);
Reject(() => startupProfiles.Create("test", AppLanguage.English), "legacy creation cannot duplicate a named profile's display label");
Check(startupProfiles.ResolveStartupProfile(["--profile", "test"]) == testIdentity, "reported Test launch opens the existing named profile");
var oldShadow = Path.Combine(startupData, "Profiles", "Test");Directory.CreateDirectory(oldShadow);
File.WriteAllText(Path.Combine(oldShadow, "settings.json"), "{}");
Reject(() => startupProfiles.ResolveStartupProfile(["--profile", "Test"]), "already duplicated display names fail safely rather than choosing the wrong account");
Check(startupProfiles.ResolveStartupProfile(["--profile", testIdentity]) == testIdentity, "fixed identity remains an unambiguous recovery option for older duplicate labels");
startupProfiles.Rename("Test", "旧的空白配置");
Check(startupProfiles.ResolveStartupProfile(["--profile", "Test"]) == testIdentity, "renaming the old shadow restores display-name launch to the intended profile");
var concurrent = await Task.WhenAll(Enumerable.Range(0, 2).Select(_ => Task.Run(() =>
{
    try { return new ProfileService(Path.Combine(testDirectory, "startup-app"), startupData).CreateNamedProfile("并发新增", AppLanguage.English); }
    catch (Exception ex) when (ex is IOException or InvalidOperationException) { return null; }
})));
Check(concurrent.Count(result => result is not null) == 1 && startupProfiles.List().Count(profile => startupProfiles.DisplayName(profile) == "并发新增") == 1,
    "concurrent profile creation cannot publish duplicate display names");
using (startupProfiles.AcquireLease(firstStartup)) startupProfiles.SetStartupProfile(firstStartup);
Check(new ProfileService(Path.Combine(testDirectory, "startup-app"), startupData).StartupProfileName == firstStartup,
    "default selection persists and allows an active profile");
Check(startupProfiles.ResolveStartupProfile([]) == firstStartup &&
    startupProfiles.ResolveStartupProfile(["--profile", secondStartup.ToLowerInvariant()]) == secondStartup &&
    startupProfiles.ResolveStartupProfile(["--profile", "Default"]) == ProfileService.DefaultProfile,
    "explicit profile arguments override default selection including original default");
startupProfiles.Rename(firstStartup, "重命名的默认配置");
Check(startupProfiles.StartupProfileName == firstStartup && startupProfiles.DisplayName(firstStartup) == "重命名的默认配置",
    "renaming default preserves launch identity and data location");
Reject(() => startupProfiles.Delete(firstStartup), "selected default cannot be deleted");
startupProfiles.SetStartupProfile(secondStartup);
startupProfiles.Delete(firstStartup);
Check(!startupProfiles.List().Contains(firstStartup) && startupProfiles.StartupProfileName == secondStartup,
    "changing default releases the former inactive default for deletion");
Reject(() => startupProfiles.Delete(ProfileService.DefaultProfile), "original fallback profile remains protected");
foreach (var preference in new[] { "{invalid", "{\"Profile\":\"missing\"}", "{\"Profile\":\"../unsafe\"}", "{\"Profile\":42}" })
{
    File.WriteAllText(Path.Combine(startupData, "startup-profile.json"), preference);
    Check(startupProfiles.StartupProfileName == ProfileService.DefaultProfile, "invalid or stale startup preference safely falls back: " + preference);
}
var zoomService = new SettingsService(Path.Combine(testDirectory, "zoom-profile"));
var extensionSettings = new SettingsService(Path.Combine(testDirectory, "extension-settings"));
var skippedUpdates = new SettingsService(Path.Combine(testDirectory, "skipped-update-profile"));
await skippedUpdates.LoadAsync();
Check(skippedUpdates.Current.SkippedStartupUpdateVersion == string.Empty,
    "new profiles have no skipped update version");
skippedUpdates.Current.SkippedStartupUpdateVersion = "0.4.2";
await skippedUpdates.SaveAsync();
var reloadedUpdates = new SettingsService(Path.Combine(testDirectory, "skipped-update-profile"));
await reloadedUpdates.LoadAsync();
await extensionSettings.LoadAsync();
Check(extensionSettings.Current.GraphicsBackend == BrowserGraphicsBackend.Default,
    "existing profiles without graphics preference retain automatic backend");
var graphicsSettings = new SettingsService(Path.Combine(testDirectory, "graphics-profile"));
await graphicsSettings.LoadAsync();
foreach (var backend in Enum.GetValues<BrowserGraphicsBackend>())
{
    graphicsSettings.Current.GraphicsBackend = backend;
    await graphicsSettings.SaveAsync();
    var restoredGraphics = new SettingsService(Path.Combine(testDirectory, "graphics-profile"));
    await restoredGraphics.LoadAsync();
    Check(restoredGraphics.Current.GraphicsBackend == backend && extensionSettings.Current.GraphicsBackend == BrowserGraphicsBackend.Default,
        $"graphics choice {backend} survives reload and stays isolated between profiles");
}
var invalidGraphics = new AppSettings { GraphicsBackend = (BrowserGraphicsBackend)999 };
Check(extensionSettings.Current.UserAgentMode == BrowserUserAgentMode.Default, "existing profiles keep default browser identity");
Check(!extensionSettings.Current.MuteGameWindows, "game window mute defaults off for existing profiles");
graphicsSettings.Current.MuteGameWindows = true;
await graphicsSettings.SaveAsync();
var restoredMute = new SettingsService(Path.Combine(testDirectory, "graphics-profile"));
await restoredMute.LoadAsync();
Check(restoredMute.Current.MuteGameWindows && !extensionSettings.Current.MuteGameWindows, "game window mute persists independently per account");
foreach (var identity in Enum.GetValues<BrowserUserAgentMode>())
{
    graphicsSettings.Current.UserAgentMode = identity;
    await graphicsSettings.SaveAsync();
    var restoredIdentity = new SettingsService(Path.Combine(testDirectory, "graphics-profile"));
    await restoredIdentity.LoadAsync();
    Check(restoredIdentity.Current.UserAgentMode == identity && extensionSettings.Current.UserAgentMode == BrowserUserAgentMode.Default,
        $"browser identity {identity} survives reload and stays isolated between profiles");
}
var invalidIdentity = new AppSettings { UserAgentMode = (BrowserUserAgentMode)999 };
SettingsService.Normalize(invalidIdentity);
Check(invalidIdentity.UserAgentMode == BrowserUserAgentMode.Default, "invalid browser identity recovers to default");
SettingsService.Normalize(invalidGraphics);
Check(invalidGraphics.GraphicsBackend == BrowserGraphicsBackend.Default,
    "invalid numeric graphics backend recovers to automatic without discarding profile settings");
Check(reloadedUpdates.Current.SkippedStartupUpdateVersion == "0.4.2" && extensionSettings.Current.SkippedStartupUpdateVersion == string.Empty,
    "skipped update version survives reload and stays isolated between profiles");
var invalidSkip = new AppSettings { SkippedStartupUpdateVersion = "invalid version" };
SettingsService.Normalize(invalidSkip);
Check(invalidSkip.SkippedStartupUpdateVersion == string.Empty, "invalid skipped version recovers to no skipped update");
var legacySidebar = JsonSerializer.Deserialize<AppSettings>("{\"BookmarksAboveTools\":false,\"SidebarSectionRatio\":0.7}")!;
SettingsService.Normalize(legacySidebar);
Check(legacySidebar.SidebarSectionOrder.SequenceEqual(new[] { SidebarSection.Tools, SidebarSection.Bookmarks, SidebarSection.Navigation }) &&
    Math.Abs(legacySidebar.SidebarSectionWeights[SidebarSection.Bookmarks] / legacySidebar.SidebarSectionWeights[SidebarSection.Tools] - 7d / 3) < .000001,
    "legacy sidebar section order and bookmark/tool proportions migrate without losing preferences");
var damagedSidebar = new AppSettings
{
    SidebarSectionOrder = [SidebarSection.Navigation, SidebarSection.Navigation, (SidebarSection)99],
    NavigationOrder = ["navigation:home", "unknown", "navigation:home"],
    SidebarSectionWeights = new() { [SidebarSection.Tools] = double.NaN, [(SidebarSection)99] = 1 }
};
SettingsService.Normalize(damagedSidebar);
Check(damagedSidebar.SidebarSectionOrder.Count == 3 && damagedSidebar.SidebarSectionOrder[0] == SidebarSection.Navigation &&
    damagedSidebar.NavigationOrder.Count == 4 && damagedSidebar.NavigationOrder[0] == "navigation:home" &&
    damagedSidebar.SidebarSectionWeights.Count == 3 && damagedSidebar.SidebarSectionWeights.Values.All(double.IsFinite),
    "incomplete or invalid sidebar settings recover all sections and navigation icons");
Check(!SidebarLayoutPolicy.InsertAfter(true, 1, 24) && SidebarLayoutPolicy.InsertAfter(true, 23, 24) &&
    SidebarLayoutPolicy.InsertAfter(false, 1, 24), "only the first visible item accepts a before drop");
Check(SidebarLayoutPolicy.ClampDivider(900, 400, 30, SidebarLayoutPolicy.NavigationMinimum(4, 2)) == 186 &&
    SidebarLayoutPolicy.ClampDivider(-50, 400, SidebarLayoutPolicy.NavigationMinimum(4, 2), 30) == 214,
    "navigation minimum applies on either side of the divider at maximum scale");
await extensionSettings.LoadAsync();
Check(!extensionSettings.Current.ChromeExtensionsEnabled && !JsonSerializer.Deserialize<AppSettings>("{}")!.ChromeExtensionsEnabled,
    "Chrome extension experiment defaults off for both old and new settings");
Check(extensionSettings.Current.SilentDebuggerExtensionApiEnabled && JsonSerializer.Deserialize<AppSettings>("{}")!.SilentDebuggerExtensionApiEnabled,
    "Silent debugger defaults on for new profiles and older settings without the property");
extensionSettings.Current.SilentDebuggerExtensionApiEnabled = false;
extensionSettings.Current.ChromeExtensionsEnabled = true;
extensionSettings.Current.SidebarSectionOrder = [SidebarSection.Navigation, SidebarSection.Tools, SidebarSection.Bookmarks];
extensionSettings.Current.NavigationOrder = ["navigation:home", "navigation:reload", "navigation:back", "navigation:quick-access"];
extensionSettings.Current.SidebarLayoutLocked = true;
extensionSettings.Current.BookmarkDragReorderEnabled = false;
extensionSettings.Current.ToolOrder = ["settings", "top", "new-window", "more", "settings", "accounts"];
extensionSettings.Current.HiddenTools = ["fit", "more", "fit", "new-window", "navigation:back", "navigation:home"];
extensionSettings.Current.Extensions.Add(new BrowserExtensionEntry { FolderPath = "C:\\probe", PinnedToToolbar = false,
    SiteAccess = ExtensionSiteAccess.SelectedSites, AllowedSites = ["https://example.com/*"], AllowUserScripts = true,
    GrantedOptionalPermissions = ["downloads"], ManifestKey = "test-public-key" });
await extensionSettings.SaveAsync();
var restartedExtensions = new SettingsService(Path.Combine(testDirectory, "extension-settings"));
await restartedExtensions.LoadAsync();
Check(restartedExtensions.Current.ChromeExtensionsEnabled && restartedExtensions.Current.ToolOrder.SequenceEqual(new[] { "settings", "top", "new-window", "accounts" }) &&
    restartedExtensions.Current.HiddenTools.SequenceEqual(new[] { "fit", "new-window", "navigation:back", "navigation:home" }), "toolbar and navigation visibility persist including new window while More stays outside the configurable list");
Check(!restartedExtensions.Current.SilentDebuggerExtensionApiEnabled, "Explicit silent debugger off survives settings reload");
Check(restartedExtensions.Current.SidebarLayoutLocked && !restartedExtensions.Current.BookmarkDragReorderEnabled &&
    restartedExtensions.Current.SidebarSectionOrder.SequenceEqual(extensionSettings.Current.SidebarSectionOrder) &&
    restartedExtensions.Current.NavigationOrder.SequenceEqual(extensionSettings.Current.NavigationOrder),
    "three section order, navigation order and independent layout/bookmark locks persist");
var savedExtension = restartedExtensions.Current.Extensions.Single();
Check(!savedExtension.PinnedToToolbar && savedExtension.AllowUserScripts && savedExtension.SiteAccess == ExtensionSiteAccess.SelectedSites &&
    savedExtension.AllowedSites.SequenceEqual(new[] { "https://example.com/*" }) && savedExtension.GrantedOptionalPermissions.Contains("downloads") &&
    savedExtension.ManifestKey == "test-public-key", "extension identity, pinning and permission choices survive settings reload");
restartedExtensions.Current.Extensions.Add(new BrowserExtensionEntry { FolderPath = "C:\\second-plugin", Name = "Second plugin", PinnedToToolbar = true });
await restartedExtensions.SaveAsync();
var multipleExtensions = new SettingsService(Path.Combine(testDirectory, "extension-settings"));
await multipleExtensions.LoadAsync();
Check(multipleExtensions.Current.Extensions.Count == 2 &&
    multipleExtensions.Current.Extensions.Any(x => x.FolderPath == "C:\\probe") &&
    multipleExtensions.Current.Extensions.Any(x => x.FolderPath == "C:\\second-plugin" && x.PinnedToToolbar),
    "multiple plugins survive settings reload without replacing the first entry");
await zoomService.LoadAsync();
Check(zoomService.Current.PrimaryBrowserZoom == 1 && zoomService.Current.SecondaryBrowserZoom == 1,
    "browser zoom defaults to 100 percent for old and new profiles");
zoomService.Current.PrimaryBrowserZoom = 1.3;
zoomService.Current.SecondaryBrowserZoom = .8;
await zoomService.SaveAsync();
var restartedZoomService = new SettingsService(Path.Combine(testDirectory, "zoom-profile"));
await restartedZoomService.LoadAsync();
Check(restartedZoomService.Current.PrimaryBrowserZoom == 1.3 && restartedZoomService.Current.SecondaryBrowserZoom == .8,
    "independent primary and secondary zoom survives settings reload");
var otherZoomService = new SettingsService(Path.Combine(testDirectory, "other-zoom-profile"));
await otherZoomService.LoadAsync();
Check(otherZoomService.Current.PrimaryBrowserZoom == 1 && otherZoomService.Current.SecondaryBrowserZoom == 1,
    "browser zoom stays isolated between profiles");
var invalidZoom = new AppSettings { PrimaryBrowserZoom = double.NaN, SecondaryBrowserZoom = 9 };
SettingsService.Normalize(invalidZoom);
Check(invalidZoom.PrimaryBrowserZoom == 1 && invalidZoom.SecondaryBrowserZoom == 2.5,
    "invalid and excessive zoom is normalized safely");
invalidZoom.PrimaryBrowserZoom = -.2;
SettingsService.Normalize(invalidZoom);
Check(invalidZoom.PrimaryBrowserZoom == .5, "browser zoom retains the 50 percent minimum");
var absentInstallDirectory = Path.Combine(testDirectory, "absent-install");
var isolatedDataDirectory = Path.Combine(testDirectory, "isolated-appdata");
var dataOnlyProfiles = new ProfileService(absentInstallDirectory, isolatedDataDirectory);
var dataOnlyId = dataOnlyProfiles.CreateNamedProfile("仅使用 AppData", AppLanguage.English);
using (dataOnlyProfiles.AcquireLease(dataOnlyId))
    Check(dataOnlyProfiles.List().Contains(dataOnlyId) && !Directory.Exists(absentInstallDirectory),
        "profile data, registry and locks do not create or write the installation directory");
Check(profiles.List().SequenceEqual(new[] { "Default" }), "default profile always listed");
Check(!new AppSettings().KeepBackdropWhenInactive && !JsonSerializer.Deserialize<AppSettings>("{}")!.KeepBackdropWhenInactive,
    "inactive backdrop persistence defaults off for new and existing settings");
Check(JsonSerializer.Deserialize<AppSettings>(JsonSerializer.Serialize(new AppSettings { KeepBackdropWhenInactive = true }))!.KeepBackdropWhenInactive,
    "inactive backdrop opt-in is persisted");
Check(BackdropActivationPolicy.IsInputActive(false, true, false) && !BackdropActivationPolicy.IsInputActive(false, false, false) &&
    BackdropActivationPolicy.IsInputActive(true, false, false) && BackdropActivationPolicy.IsInputActive(false, false, true),
    "backdrop activation honors inactive opt-in, active focus and existing owned-toolbar exception");
Check(new AppSettings().AutoFlipDockedPanels && JsonSerializer.Deserialize<AppSettings>("{}")!.AutoFlipDockedPanels,
    "automatic dock side switching stays on for new and old settings");
Check(!JsonSerializer.Deserialize<AppSettings>(JsonSerializer.Serialize(new AppSettings { AutoFlipDockedPanels = false }))!.AutoFlipDockedPanels,
    "automatic dock side switching can be disabled and persisted");
Check(new AppSettings().AutoCropGameContentOnPageLoad && JsonSerializer.Deserialize<AppSettings>("{}")!.AutoCropGameContentOnPageLoad,
    "automatic game content cropping stays on for new and old settings");
Check(!JsonSerializer.Deserialize<AppSettings>(JsonSerializer.Serialize(new AppSettings { AutoCropGameContentOnPageLoad = false }))!.AutoCropGameContentOnPageLoad,
    "automatic game content cropping can be disabled and persisted");
Check(DockedPanelPlacementPolicy.ChooseSide(TarouDockMode.Right, true, false, 400, 10, true) == TarouDockMode.Left &&
    DockedPanelPlacementPolicy.ChooseSide(TarouDockMode.Right, true, false, 400, 10, false) == TarouDockMode.Right,
    "bookmark docking flips only when automatic switching is on");
Check(DockedPanelPlacementPolicy.ChooseSide(TarouDockMode.Left, false, true, 10, 400, true) == TarouDockMode.Right &&
    DockedPanelPlacementPolicy.ChooseSide(TarouDockMode.Left, false, false, 10, 100, false) == TarouDockMode.Left,
    "left edge and both-sides-tight respect the switch");
Check(DockedPanelPlacementPolicy.ChoosePopupX(1800, 1200, 300, 0, 1920, true) == 1200 &&
    DockedPanelPlacementPolicy.ChoosePopupX(1800, 1200, 300, 0, 1920, false) == 1800 &&
    DockedPanelPlacementPolicy.ChoosePopupX(-2000, -1500, 300, -1920, 1920, true) == -1500,
    "popup switching handles screen edges and negative monitor coordinates");
Check(DockedPanelPlacementPolicy.ConstrainX(1800, 300, 0, 1920, false) == 1800 &&
    DockedPanelPlacementPolicy.ConstrainX(-200, 300, 0, 1920, false) == -200 &&
    DockedPanelPlacementPolicy.ConstrainX(-2000, 300, -1920, 1920, false) == -2000,
    "locked docking preserves attachment outside both screen edges and negative-coordinate monitors");
Check(DockedPanelPlacementPolicy.ConstrainX(1800, 300, 0, 1920, true) == 1620 &&
    DockedPanelPlacementPolicy.ConstrainX(-200, 300, 0, 1920, true) == 0,
    "automatic and free-floating placement still stays on screen");
Check(new AppSettings().LocalCacheEnabled, "local cache is enabled by default for new configurations");
Check(!new AppSettings().MemoryCacheEnabled && new AppSettings().MemoryCacheLimitMiB == 64,
    "optional RAM cache defaults off with a 64 MiB payload budget");
var oldCacheSettings = JsonSerializer.Deserialize<AppSettings>("{\"LocalCacheEnabled\":true}")!;
Check(!oldCacheSettings.MemoryCacheEnabled, "older configurations do not silently enable RAM caching");
Check(!new AppSettings().PagePrefetchEnabled && !oldCacheSettings.PagePrefetchEnabled,
    "page-aware preloading defaults off for new and older configurations");
Check(!new AppSettings().DependencyPrefetchEnabled && !oldCacheSettings.DependencyPrefetchEnabled,
    "static dependency prefetch defaults off for new and older configurations");
Check(JsonSerializer.Deserialize<AppSettings>(JsonSerializer.Serialize(new AppSettings { DependencyPrefetchEnabled = true }))!.DependencyPrefetchEnabled,
    "static dependency prefetch opt-in survives serialization");
Check(JsonSerializer.Deserialize<AppSettings>(JsonSerializer.Serialize(new AppSettings { PagePrefetchEnabled = true }))!.PagePrefetchEnabled,
    "page-aware preloading opt-in survives settings serialization");
Check(!oldCacheSettings.BackgroundCacheDownloadsPaused,
    "older configurations retain normal background completion unless explicitly paused");
Check((string?)typeof(ProfileService).GetField("_dataDirectory", BindingFlags.Instance | BindingFlags.NonPublic)!
    .GetValue(new ProfileService(configurationDirectory)) ==
    Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Grancypher"),
    "default application data uses only the Grancypher directory name");
Reject(() => profiles.Delete("default"), "default protected case-insensitively");
foreach (var invalid in new[] { "", "../outside", "a.b", "a/b", "a\\b", "CON", "NUL", new string('x', 49) })
    Reject(() => profiles.Create(invalid, AppLanguage.English), "reject invalid name: " + invalid);
profiles.Create("测试账户", AppLanguage.Japanese);
using (var document = JsonDocument.Parse(File.ReadAllText(profiles.SettingsPath("测试账户"))))
{
    Check(document.RootElement.GetProperty("CookiesDirectory").GetString() == Path.Combine(profiles.ProfileDirectory("测试账户"), "WebView2"), "new Cookies stored beside account settings");
    Check(document.RootElement.GetProperty("CacheDirectory").GetString() == "", "new profile uses default shared cache");
    Check(document.RootElement.GetProperty("LocalCacheEnabled").GetBoolean(), "new profile cache starts enabled");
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
Check(profiles.SettingsPath("Alpha") == Path.Combine(dataDirectory, "Profiles", "Alpha", "settings.json"), "settings stored in independent account folder under application data");
using (var createdSettings = JsonDocument.Parse(File.ReadAllText(profiles.SettingsPath("Alpha"))))
    Check(!createdSettings.RootElement.TryGetProperty("Bookmarks", out _) &&
        File.Exists(Path.Combine(profiles.ProfileDirectory("Alpha"), "bookmarks.json")),
        "new profiles immediately store settings and bookmarks in separate files");
File.WriteAllText(Path.Combine(configurationDirectory, "settings.Legacy.json"), "{\"Language\":\"English\",\"HomeUrl\":\"https://example.com/\"}");
profiles.MigrateLegacyProfile("Legacy");
Check(!File.Exists(Path.Combine(configurationDirectory, "settings.Legacy.json")) &&
    File.ReadAllText(profiles.SettingsPath("Legacy")).Contains("https://example.com/"), "legacy flat settings migrated without losing data");
Reject(() => profiles.Create("alpha", AppLanguage.English), "case-insensitive duplicates rejected");
Check(profiles.ResolveName("ALPHA") == "Alpha", "existing profile casing canonicalized");
var alphaDirectory = profiles.ProfileDirectory("Alpha");
profiles.Rename("Alpha", "我的主账户 / GBF");
profiles.Rename("Default", "默认主账户");
Check(new ProfileService(configurationDirectory, dataDirectory).DisplayName("Alpha") == "我的主账户 / GBF" &&
    profiles.ProfileDirectory("Alpha") == alphaDirectory && profiles.List().Contains("Alpha"),
    "display name persists independently of folder and launch identity");
Check(profiles.DisplayName("Default") == "默认主账户", "default profile can be renamed");
Reject(() => profiles.Delete("Default"), "renamed default profile still cannot be deleted");
Reject(() => profiles.Rename("Alpha", "  "), "empty display names rejected");
Reject(() => profiles.Rename("Alpha", "bad\nname"), "control characters rejected in display names");
var namedIdentity = profiles.CreateNamedProfile("新账户 / Main", AppLanguage.English);
Check(ProfileService.IsValidName(namedIdentity) && profiles.DisplayName(namedIdentity) == "新账户 / Main" &&
    Path.GetFileName(profiles.ProfileDirectory(namedIdentity)) == namedIdentity,
    "new profiles also separate unrestricted display labels from safe folder identities");
profiles.Delete(namedIdentity);
using (var lease = profiles.AcquireLease("测试账户"))
using (var second = profiles.AcquireLease("测试账户"))
{
    Check(profiles.IsInUse("测试账户"), "multiple instances allowed and detected");
    Reject(() => profiles.Delete("测试账户"), "active profile cannot be removed");
}
var childStart = new ProcessStartInfo(Environment.ProcessPath!) { RedirectStandardInput = true, RedirectStandardOutput = true, UseShellExecute = false };
childStart.ArgumentList.Add("--lease");
childStart.ArgumentList.Add(configurationDirectory);
childStart.ArgumentList.Add(dataDirectory);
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
    File.Exists(Path.Combine(movedProfileFolder, "bookmarks.json")) &&
    File.ReadAllText(Path.Combine(movedProfileFolder, "WebView2", "login-probe")) == "retained" &&
    profiles.GetCookiesDirectory("MoveMe") == Path.Combine(movedProfileFolder, "WebView2") &&
    !Directory.Exists(originalProfileFolder),
    "settings, independent bookmarks and Cookies move together into the chosen folder");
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
var invalidChoiceFolder = Path.Combine(testDirectory, "invalid-choice");
Directory.CreateDirectory(invalidChoiceFolder);
foreach (var invalidJson in new[] { "{}", "[]", "{\"unknown\":true}", "{\"Language\":\"invalid\"}",
    "{\"WindowWidth\":\"wide\"}", "{\"Bookmarks\":null}", "{\"Bookmarks\":[null]}" })
{
    File.WriteAllText(Path.Combine(invalidChoiceFolder, "settings.json"), invalidJson);
    Reject(() => profiles.ScheduleRelocation("ExistingChoice", invalidChoiceFolder, ProfileRelocationMode.Existing),
        "invalid existing settings rejected before selecting folder: " + invalidJson);
    Check(profiles.PendingRelocation("ExistingChoice") is null, "invalid selection does not change current profile");
}
var priorExistingFolder = profiles.ProfileDirectory("ExistingChoice");
var existingChoiceFolder = Path.Combine(testDirectory, "existing-choice");
Directory.CreateDirectory(Path.Combine(existingChoiceFolder, "WebView2"));
File.WriteAllText(Path.Combine(existingChoiceFolder, "settings.json"),
    JsonSerializer.Serialize(new AppSettings { HomeUrl = "https://example.com/existing", LocalCacheEnabled = false }));
File.WriteAllText(Path.Combine(existingChoiceFolder, "WebView2", "login-probe"), "existing-cookie");
profiles.ScheduleRelocation("ExistingChoice", existingChoiceFolder, ProfileRelocationMode.Existing);
Check(profiles.PendingRelocationMode("ExistingChoice") == ProfileRelocationMode.Existing &&
    profiles.TryCompletePendingRelocation("ExistingChoice"), "existing folder selected without copying old profile");
var existingService = new SettingsService(profiles.ProfileDirectory("ExistingChoice"));
await existingService.LoadAsync();
Check(existingService.Current.HomeUrl == "https://example.com/existing" &&
    !existingService.Current.LocalCacheEnabled &&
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

var originalNewChoiceFolder = Path.Combine(dataDirectory, "Profiles", "NewChoice");
Directory.CreateDirectory(Path.Combine(originalNewChoiceFolder, "WebView2"));
File.WriteAllText(Path.Combine(originalNewChoiceFolder, "WebView2", "original-login"), "original-login");
profiles.ScheduleRelocation("NewChoice", originalNewChoiceFolder, ProfileRelocationMode.Existing);
Check(profiles.TryCompletePendingRelocation("NewChoice") &&
    profiles.ProfileDirectory("NewChoice") == originalNewChoiceFolder &&
    File.ReadAllText(Path.Combine(profiles.GetCookiesDirectory("NewChoice"), "original-login")) == "original-login",
    "an empty new profile can switch back to its own original installation profile folder and cookies");
profiles.ScheduleRelocation("NewChoice", profiles.ProfileDirectory("Alpha"), ProfileRelocationMode.Existing);
Check(profiles.PendingRelocation("NewChoice") == profiles.ProfileDirectory("Alpha"),
    "another account's valid configuration folder can be selected");
Reject(() => profiles.ScheduleRelocation("NewChoice", configurationDirectory, ProfileRelocationMode.Existing),
    "returning to own profile does not permit using the program root");
var nestedNewFolder = Path.Combine(dataDirectory, "Profiles", "ChosenEmpty");
Directory.CreateDirectory(nestedNewFolder);
profiles.ScheduleRelocation("NewChoice", nestedNewFolder, ProfileRelocationMode.New);
Check(profiles.TryCompletePendingRelocation("NewChoice") && profiles.ProfileDirectory("NewChoice") == nestedNewFolder,
    "empty direct subfolder under Profiles is a valid destination");
Check(!profiles.List().Contains("ChosenEmpty") && profiles.List().Contains("NewChoice"),
    "chosen folder is not misidentified as a duplicate account");
profiles.ScheduleRelocation("NewChoice", originalNewChoiceFolder, ProfileRelocationMode.Existing);
Check(profiles.TryCompletePendingRelocation("NewChoice"), "returning to original profile remains possible after an internal-folder relocation");
profiles.Create("OtherChoice", AppLanguage.English);
profiles.ScheduleRelocation("OtherChoice", profiles.ProfileDirectory("Alpha"), ProfileRelocationMode.Existing);
Check(profiles.TryCompletePendingRelocation("OtherChoice") && profiles.List().Contains("Alpha") &&
    profiles.List().Contains("OtherChoice") && profiles.GetCookiesDirectory("OtherChoice") == profiles.GetCookiesDirectory("Alpha"),
    "loading another account's folder preserves both identities and uses the chosen cookies");
Reject(() => profiles.Delete("OtherChoice"), "deletion still protects jointly referenced Cookies");

var backupProfileFolder = Path.Combine(testDirectory, "backup-profile");
var backupService = new SettingsService(backupProfileFolder);
await backupService.LoadAsync();
backupService.Current.CookiesDirectory = Path.Combine(backupProfileFolder, "WebView2");
backupService.Current.HomeUrl = "https://example.com/original";
await backupService.SaveAsync();
var backupPath = Path.Combine(testDirectory, "user-profile-backup.json");
var bookmarksBeforeSettingsRestore = File.ReadAllBytes(backupService.BookmarksPath);
var bookmarksWriteTime = File.GetLastWriteTimeUtc(backupService.BookmarksPath);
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
Check(File.ReadAllBytes(backupService.BookmarksPath).SequenceEqual(bookmarksBeforeSettingsRestore) &&
    File.GetLastWriteTimeUtc(backupService.BookmarksPath) == bookmarksWriteTime,
    "settings restore does not write the bookmarks file");
var settingsBeforeBookmarksRestore = File.ReadAllBytes(backupService.SettingsPath);
var settingsWriteTime = File.GetLastWriteTimeUtc(backupService.SettingsPath);
var bookmarksBackupPath = Path.Combine(testDirectory, "bookmarks-backup.json");
backupService.Current.Bookmarks = [new Bookmark { Id = "restored-folder", Title = "Folder", IsFolder = true },
    new Bookmark { Id = "restored-bookmark", ParentId = "restored-folder", Title = "Restored", Url = "https://example.com/bookmark" }];
await backupService.ExportBookmarksAsync(bookmarksBackupPath);
backupService.Current.Bookmarks = [];
await backupService.ImportBookmarksAsync(bookmarksBackupPath);
Check(File.ReadAllBytes(backupService.SettingsPath).SequenceEqual(settingsBeforeBookmarksRestore) &&
    File.GetLastWriteTimeUtc(backupService.SettingsPath) == settingsWriteTime,
    "bookmarks restore does not write the settings file");
var reloadedBackupService = new SettingsService(backupProfileFolder);
await reloadedBackupService.LoadAsync();
Check(reloadedBackupService.Current.HomeUrl == "https://example.com/restored" &&
    reloadedBackupService.Current.Bookmarks.Count == 2 &&
    reloadedBackupService.Current.Bookmarks[1].ParentId == "restored-folder",
    "independently restored settings and bookmark hierarchy survive restart");
reloadedBackupService.Current.Bookmarks.Clear();
reloadedBackupService.Save();
await reloadedBackupService.LoadAsync();
Check(reloadedBackupService.Current.Bookmarks.Count == 0 &&
    !JsonDocument.Parse(File.ReadAllText(reloadedBackupService.SettingsPath)).RootElement.TryGetProperty("Bookmarks", out _),
    "synchronous save keeps empty bookmarks separate without repopulating defaults");

var legacyBookmarkFolder = Path.Combine(testDirectory, "legacy-bookmarks");
Directory.CreateDirectory(legacyBookmarkFolder);
var legacyBookmarkSettings = new AppSettings { HomeUrl = "https://example.com/legacy",
    Bookmarks = [new Bookmark { Id = "legacy-bookmark", Title = "Legacy", Url = "https://example.com/old" }] };
File.WriteAllText(Path.Combine(legacyBookmarkFolder, "settings.json"), JsonSerializer.Serialize(legacyBookmarkSettings));
var legacyBookmarkService = new SettingsService(legacyBookmarkFolder);
await legacyBookmarkService.LoadAsync();
Check(legacyBookmarkService.Current.Bookmarks.Single().Id == "legacy-bookmark" &&
    legacyBookmarkService.Current.HomeUrl == "https://example.com/legacy" &&
    File.Exists(legacyBookmarkService.BookmarksPath) &&
    !JsonDocument.Parse(File.ReadAllText(legacyBookmarkService.SettingsPath)).RootElement.TryGetProperty("Bookmarks", out _),
    "old embedded bookmarks migrate without losing settings or bookmark identifiers");
File.WriteAllText(legacyBookmarkService.SettingsPath, JsonSerializer.Serialize(legacyBookmarkSettings));
File.WriteAllText(legacyBookmarkService.BookmarksPath, "[]");
await legacyBookmarkService.LoadAsync();
Check(legacyBookmarkService.Current.Bookmarks.Count == 0,
    "existing independent bookmark file wins over stale embedded bookmarks even when empty");
File.WriteAllText(legacyBookmarkService.SettingsPath, "broken settings");
File.WriteAllText(legacyBookmarkService.BookmarksPath, File.ReadAllText(bookmarksBackupPath));
await legacyBookmarkService.LoadAsync();
Check(legacyBookmarkService.Current.Bookmarks.Count == 2,
    "damaged program settings do not prevent loading independent bookmarks");
File.WriteAllText(legacyBookmarkService.SettingsPath, JsonSerializer.Serialize(legacyBookmarkSettings));
File.WriteAllText(legacyBookmarkService.BookmarksPath, "broken bookmarks");
await legacyBookmarkService.LoadAsync();
Check(File.ReadAllText(legacyBookmarkService.BookmarksPath) == "broken bookmarks" &&
    JsonDocument.Parse(File.ReadAllText(legacyBookmarkService.SettingsPath)).RootElement.TryGetProperty("Bookmarks", out _),
    "failed bookmark load preserves both the damaged file and unmigrated legacy source");
await legacyBookmarkService.ImportSettingsAsync(backupPath);
legacyBookmarkService.Save();
Check(File.ReadAllText(legacyBookmarkService.BookmarksPath) == "broken bookmarks",
    "settings restore and subsequent save preserve an unreadable bookmark file");
await legacyBookmarkService.ImportBookmarksAsync(bookmarksBackupPath);
await legacyBookmarkService.LoadAsync();
Check(legacyBookmarkService.Current.Bookmarks.Count == 2,
    "explicit bookmark restore recovers an unreadable bookmark file");
Check(otherZoomService.Current.Bookmarks.Count != 0 &&
    otherZoomService.BookmarksPath != reloadedBackupService.BookmarksPath,
    "bookmark changes remain isolated between user profiles");

var debugFolder = Path.Combine(testDirectory, "debug-profile");
var defaultCookiesSource = Path.Combine(testDirectory, "explicit-default-cookies");
Directory.CreateDirectory(defaultCookiesSource);
File.WriteAllText(Path.Combine(defaultCookiesSource, "login"), "default-login");
File.WriteAllText(profiles.SettingsPath("Default"), JsonSerializer.Serialize(new AppSettings { CookiesDirectory = defaultCookiesSource }));
profiles.EnsureCoLocatedCookies("Default", defaultCookiesSource);
Check(profiles.GetCookiesDirectory("Default") == Path.Combine(profiles.ProfileDirectory("Default"), "WebView2") &&
    File.ReadAllText(Path.Combine(profiles.GetCookiesDirectory("Default"), "login")) == "default-login" &&
    File.Exists(Path.Combine(defaultCookiesSource, "login")),
    "default profile now uses co-located cookies without destroying source data");
profiles.EnsureCoLocatedCookies("Default", defaultCookiesSource);
Check(profiles.DisplayName("Default") == "默认主账户", "Cookies migration retains default display name and is idempotent");
profiles.Create("CookieConflict", AppLanguage.English);
var conflictCookies = profiles.GetCookiesDirectory("CookieConflict");
Directory.CreateDirectory(conflictCookies);
File.WriteAllText(Path.Combine(conflictCookies, "login"), "other-login");
Reject(() => profiles.EnsureCoLocatedCookies("CookieConflict", defaultCookiesSource),
    "co-location never merges or overwrites existing cookies");
Check(File.ReadAllText(Path.Combine(conflictCookies, "login")) == "other-login",
    "failed co-location preserves target cookies");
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
        var argumentCount = placeholders.Select(value => int.Parse(value[1..^1])).DefaultIfEmpty().Max() + 1;
        var formatArguments = Enumerable.Range(0, argumentCount).Select(index =>
            index == 0 ? (object)"我的账户 C:\\Data\\abc?x=1" : $"第 {index + 1} 项").ToArray();
        var message = string.Format(source, formatArguments);
        for (var index = 0; index < 3; index++)
            Check(LocalizationService.Translate(message, (AppLanguage)(index + 1)) ==
                  string.Format(translations[index], formatArguments), "dynamic translation: " + source);
    }
}
foreach (var relative in new[] { "MainWindow.Profiles.cs", "ProfileManagerWindow.xaml.cs", "Services/ProfileService.cs" })
{
    var code = File.ReadAllText(Path.Combine(args.FirstOrDefault() ?? Directory.GetCurrentDirectory(), "src", "GranblueBrowser", relative));
    foreach (Match literal in Regex.Matches(code, "\"([^\"\r\n]*[\\u4e00-\\u9fff][^\"\r\n]*)\""))
        Check(strings.ContainsKey(literal.Groups[1].Value), "account UI localization coverage: " + literal.Groups[1].Value);
}
Check(LocalizationService.Translate("自定义账户名字 / https://example.com", AppLanguage.English) == "自定义账户名字 / https://example.com", "unrecognized user content is preserved");
var workspace = args.FirstOrDefault() ?? Directory.GetCurrentDirectory();
foreach (var relative in new[] { "SettingsWindow.xaml.cs", "WelcomeWindow.xaml.cs", "BookmarkManagerWindow.cs" })
{
    var pickerCode = File.ReadAllText(Path.Combine(workspace, "src", "GranblueBrowser", relative));
    Check(pickerCode.Contains("using Microsoft.Windows.Storage.Pickers;") &&
        !pickerCode.Contains("using Windows.Storage.Pickers;") &&
        !pickerCode.Contains("InitializeWithWindow.Initialize(picker") &&
        Regex.Matches(pickerCode, @"new (?:FolderPicker|FileOpenPicker|FileSavePicker)\(").Count ==
        Regex.Matches(pickerCode, @"new (?:FolderPicker|FileOpenPicker|FileSavePicker)\(AppWindow.Id\)").Count,
        "every picker uses the elevated-compatible desktop API and owning window: " + relative);
}
foreach (var relative in new[] { "SettingsWindow.xaml", "WelcomeWindow.xaml", "MainWindow.xaml", "AboutWindow.xaml", "ProfileManagerWindow.xaml" })
{
    var document = XDocument.Load(Path.Combine(workspace, "src", "GranblueBrowser", relative));
    foreach (var attr in document.Descendants().Attributes().Where(a => a.Name.LocalName is "Text" or "Header" or "Content" or "PlaceholderText" or "ToolTipService.ToolTip"))
    {
        var value = attr.Value;
        if (!Regex.IsMatch(value, @"[\u4e00-\u9fff]") || value is "简体中文" or "繁體中文" or "日本語") continue;
Check(strings.ContainsKey(value), "XAML localization coverage: " + relative + ": " + value);
    }
}
// Removed features must not erase opaque data in an existing profile or backup.
var opaqueDirectory = Path.Combine(testDirectory, "removed-feature-data");
Directory.CreateDirectory(opaqueDirectory);
var originalNotes = "[{\"Id\":\"legacy-note\",\"Title\":\"保留笔记\",\"Content\":\"原有内容\",\"IsLocked\":true}]";
await File.WriteAllTextAsync(Path.Combine(opaqueDirectory, "settings.json"), "{\"Notes\":" + originalNotes + ",\"MemoListVisible\":false}");
var opaque = new SettingsService(opaqueDirectory);
await opaque.LoadAsync(); await opaque.SaveAsync();
var opaqueSaved = System.Text.Json.Nodes.JsonNode.Parse(await File.ReadAllTextAsync(Path.Combine(opaqueDirectory, "settings.json")))!;
Check(System.Text.Json.Nodes.JsonNode.DeepEquals(opaqueSaved["Notes"], System.Text.Json.Nodes.JsonNode.Parse(originalNotes)), "saving a profile preserves data from the removed memo feature");
var opaqueBackup = Path.Combine(testDirectory, "opaque-backup.json");
await opaque.ExportSettingsAsync(opaqueBackup);
var exportedOpaque = System.Text.Json.Nodes.JsonNode.Parse(await File.ReadAllTextAsync(opaqueBackup))!.AsObject();
Check(System.Text.Json.Nodes.JsonNode.DeepEquals(exportedOpaque["Notes"], System.Text.Json.Nodes.JsonNode.Parse(originalNotes)), "configuration backup preserves opaque legacy notes");
exportedOpaque.Remove("Notes"); exportedOpaque.Remove("MemoListVisible");
await File.WriteAllTextAsync(opaqueBackup, exportedOpaque.ToJsonString());
await opaque.ImportSettingsAsync(opaqueBackup);
Check(System.Text.Json.Nodes.JsonNode.DeepEquals(System.Text.Json.Nodes.JsonNode.Parse(opaque.Current.AdditionalSettings["Notes"].GetRawText()), System.Text.Json.Nodes.JsonNode.Parse(originalNotes)), "restoring an older backup preserves removed-feature data");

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
