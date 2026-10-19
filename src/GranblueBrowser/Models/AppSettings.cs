using System.Text.Json;
using System.Text.Json.Serialization;

namespace GranblueBrowser.Models;

public sealed class AppSettings
{
    // Preserve settings from removed features and newer versions without activating them.
    [JsonExtensionData]
    public Dictionary<string, JsonElement> AdditionalSettings { get; set; } = [];

    public bool MuteGameWindows { get; set; }
    public BrowserUserAgentMode UserAgentMode { get; set; } = BrowserUserAgentMode.Default;
    public bool CheckForUpdatesOnStartup { get; set; } = true;
    public string SkippedStartupUpdateVersion { get; set; } = string.Empty;
    public const string DefaultHomeUrl = "https://game.granbluefantasy.jp/#mypage";
    public const string DefaultAccentColor = "#88AEE0";

    public string HomeUrl { get; set; } = DefaultHomeUrl;
    public string QuickAccessUrl { get; set; } = string.Empty;
    public double PrimaryBrowserZoom { get; set; } = 1.0;
    public double SecondaryBrowserZoom { get; set; } = 1.0;
    public ProxyMode ProxyMode { get; set; } = ProxyMode.System;
    public string ManualProxy { get; set; } = "http://127.0.0.1:7890";
    public string PacUrl { get; set; } = "http://127.0.0.1:8123/proxy.pac";
    public double WindowOpacity { get; set; } = 1.0;
    public double LastTransparentOpacity { get; set; } = 0.8;
    public bool HighDpiOptimizationEnabled { get; set; } = true;
    public bool AutoCropGameContentOnPageLoad { get; set; } = true;
    public bool AutoFlipDockedPanels { get; set; } = true;
    public bool KeepBackdropWhenInactive { get; set; }
    public bool HidePageScrollbars { get; set; }
    public bool ContextMenusEnabled { get; set; }
    public bool ElementDraggingEnabled { get; set; }
    public bool SidebarOnLeft { get; set; }
    public int SidebarWidth { get; set; } = 34;
    public double BookmarkBarScale { get; set; } = 1;
    public BookmarkBarMode BookmarkBarMode { get; set; } = BookmarkBarMode.Integrated;
    public bool BookmarksAboveTools { get; set; } = true;
    public double SidebarSectionRatio { get; set; } = 0.5;
    public List<SidebarSection> SidebarSectionOrder { get; set; } = [];
    public Dictionary<SidebarSection, double> SidebarSectionWeights { get; set; } = [];
    public bool SidebarLayoutLocked { get; set; }
    public bool BookmarkDragReorderEnabled { get; set; } = true;
    public List<string> NavigationOrder { get; set; } = ["navigation:quick-access", "navigation:back", "navigation:reload", "navigation:home"];
    public BookmarkFloatSide BookmarkFloatSide { get; set; } = BookmarkFloatSide.Opposite;
    public BookmarkFloatDisplay BookmarkFloatDisplay { get; set; } = BookmarkFloatDisplay.Icons;
    public BookmarkFloatDisplay BookmarkEmbeddedDisplay { get; set; } = BookmarkFloatDisplay.Icons;
    public int BookmarkEmbeddedMaxRows { get; set; } = 1;
    public bool BookmarkFloatShowIcons { get; set; } = true;
    public bool BookmarkFloatDocked { get; set; } = true;
    public bool BookmarkFloatDragHandleEnabled { get; set; } = true;
    public bool BookmarkFloatDragHandleOnTop { get; set; }
    public double BookmarkFloatSurfaceTransparency { get; set; }
    public int BookmarkFloatFullWidth { get; set; } = 118;
    public int BookmarkFloatIconWidth { get; set; } = 34;
    public double BookmarkFloatOffsetX { get; set; }
    public double BookmarkFloatOffsetY { get; set; } = 48;
    public ColorMode ColorMode { get; set; } = ColorMode.Light;
    public AppLanguage Language { get; set; } = AppLanguage.SimplifiedChinese;
    public SurfaceMode SurfaceMode { get; set; } = SurfaceMode.Solid;
    public double MaterialStrength { get; set; } = 1.0;
    public TarouDockMode TarouDockMode { get; set; } = TarouDockMode.None;
    public string AccentColor { get; set; } = DefaultAccentColor;
    public int WindowWidth { get; set; } = 850;
    public int WindowHeight { get; set; } = 1100;
    public int? WindowX { get; set; }
    public int? WindowY { get; set; }
    public bool WindowMaximized { get; set; }
    public bool WindowAlwaysOnTop { get; set; }
    public bool TarouFollowAlwaysOnTop { get; set; } = true;
    public Dictionary<string, PopupWindowSize> TarouWindowSizes { get; set; } = [];
    public string BossKey { get; set; } = string.Empty;
    public string BackKey { get; set; } = string.Empty;
    public string ForwardKey { get; set; } = string.Empty;
    public string ReloadKey { get; set; } = string.Empty;
    public string HomeKey { get; set; } = string.Empty;
    public string IncreaseOpacityKey { get; set; } = string.Empty;
    public string DecreaseOpacityKey { get; set; } = string.Empty;
    public string ToggleTransparencyKey { get; set; } = string.Empty;
    public List<ShortcutBindingEntry> ShortcutBindings { get; set; } = [];
    public List<BookmarkShortcutEntry> BookmarkShortcuts { get; set; } = [];
    public string BookmarkKey { get; set; } = string.Empty; // Legacy single-bookmark binding, migrated on load.
    public string ShortcutBookmarkId { get; set; } = string.Empty;
    public List<UserScriptEntry> UserScripts { get; set; } = [];
    public bool StartInSplitView { get; set; }
    public bool LocalCacheEnabled { get; set; } = true;
    public bool MemoryCacheEnabled { get; set; }
    public int MemoryCacheLimitMiB { get; set; } = 64;
    public bool BackgroundCacheDownloadsPaused { get; set; }
    public bool PagePrefetchEnabled { get; set; }
    public bool DependencyPrefetchEnabled { get; set; }
    public string CacheDirectory { get; set; } = string.Empty;
    public string CookiesDirectory { get; set; } = string.Empty;
    [Obsolete("Kept only to migrate settings created before storage was separated.")]
    public string ProgramDataDirectory { get; set; } = string.Empty;
    public List<string> ExtensionFolders { get; set; } = [];
    public List<BrowserExtensionEntry> Extensions { get; set; } = [];
    public bool ChromeExtensionsEnabled { get; set; }
    public bool SilentDebuggerExtensionApiEnabled { get; set; } = true;
    public BrowserGraphicsBackend GraphicsBackend { get; set; } = BrowserGraphicsBackend.Default;
    public bool BackgroundJsCacheOptimizationEnabled { get; set; }
    public bool BackgroundResourceLoadingOptimizationEnabled { get; set; } = true;
    public bool RuntimeLogEnabled { get; set; }
    public List<string> ToolOrder { get; set; } = [];
    public List<string> HiddenTools { get; set; } = [];
    public List<Bookmark> Bookmarks { get; set; } =
    [
        new() { Title = "主页", Url = DefaultHomeUrl },
        new() { Title = "共斗", Url = "https://game.granbluefantasy.jp/#coopraid" },
        new() { Title = "救援", Url = "https://game.granbluefantasy.jp/#quest/assist" }
    ];
}

public enum BookmarkBarMode { Integrated, Floating, Top, Bottom }
public enum BrowserGraphicsBackend { Default, Direct3D11, OpenGL }
public enum SidebarSection { Bookmarks, Tools, Navigation }
public enum BookmarkFloatSide { Opposite, Left, Right }
public enum BookmarkFloatDisplay { Icons, Full }

public sealed class PopupWindowSize
{
    public int Width { get; set; } = 440;
    public int Height { get; set; } = 600;
}
