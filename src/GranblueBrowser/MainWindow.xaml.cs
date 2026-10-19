using GranblueBrowser.Controls;
using GranblueBrowser.Interop;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Microsoft.Web.WebView2.Core;
using Windows.ApplicationModel.DataTransfer;
using Windows.UI.ViewManagement;
using Windows.Graphics;
using WinRT.Interop;
using System.Diagnostics;

namespace GranblueBrowser;

public sealed partial class MainWindow : Window
{
    private readonly SidebarMenuLayerController _sidebarMenuLayer;
    private readonly nint _hwnd;
    private readonly WindowSnapController _windowSnap;
    private readonly SidebarMinimumSizeController _sidebarMinimumSize;
    private OverlappedPresenter? _presenter;
    private readonly List<GlobalHotkey> _bossKeys = [];
    private readonly MouseShortcutListener _mouseShortcuts;
    private readonly WindowKeyboardShortcutListener _windowKeyboardShortcuts;
    private SettingsWindow? _settingsWindow;
    private WelcomeWindow? _welcomeWindow;
    private AboutWindow? _aboutWindow;
    private BookmarkManagerWindow? _bookmarkManagerWindow;
    private FloatingBookmarkWindow? _floatingBookmarks;
    private int _visiblePinnedCount = -1;
    private uint? _sectionDividerPointerId;
    private PointInt32 _sectionDividerStartCursor;
    private BrowserPane? _activePane;
    private bool _primaryOnLeft = true;
    private readonly UISettings _systemUiSettings = new();
    private int _fitRevision;
    private bool _fittingOnDemand;
    private readonly HashSet<BrowserPane> _identityDialogPanes = [];
    private SizeInt32? _identityOriginalSize;
    private PointInt32? _identityOriginalPosition;
    private int _identityExpandedWidth;
    private bool _windowVisible = true;
    private bool _isFullScreen;
    private SizeInt32 _lastNormalSize;
    private PointInt32 _lastNormalPosition;
    private SizeInt32 _lastObservedSize;
    private PointInt32 _lastObservedPosition;
    private double _splitLeftWidthDip;
    private double _splitRightWidthDip;
    private int _splitTransitionRevision;
    private bool _splitFitRequested;
    private int? _pendingSplitFitWidth;
    private uint? _splitPointerId;
    private PointInt32 _splitStartCursor;
    private double _splitStartLeftWidthDip;
    private double _splitStartRightWidthDip;

    public MainWindow()
    {
        AppServices.Log("MainWindow constructor entered.");
        InitializeComponent();
        TarouNotificationAudio.PlayRequested += OnTarouNotificationSound;
        InitializeSidebarDividers();
        SecondaryBrowser.IsSecondaryPane = true;
        if (NativeBrowserZoom.IsEnabled)
        {
            AppServices.Log("Native browser zoom enabled; CSS page zoom and map boundary interception are disabled.");
            PrimaryBrowser.NativeZoomHandler = SecondaryBrowser.NativeZoomHandler = async (core, factor) =>
            {
                await EnsureCaptureHelperAsync();
                return await _captureBroker!.SetNativeZoomAsync(core, factor);
            };
        }
        ApplyColorfulSidebarIcons();
        AppServices.Log("MainWindow.InitializeComponent completed.");

        Title = "Grancypher";
        AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "GranblueLogo.ico"));
        _hwnd = WindowNative.GetWindowHandle(this);
        _windowKeyboardShortcuts = new WindowKeyboardShortcutListener(_hwnd, TryHandleWindowShortcut);
        _sidebarMenuLayer = new SidebarMenuLayerController(_hwnd);
        PrimaryBrowser.InitializePageCursor(_hwnd);
        SecondaryBrowser.InitializePageCursor(_hwnd);
        _sidebarMinimumSize = new SidebarMinimumSizeController(_hwnd, MinimumSidebarHeight);
        _mouseShortcutDispatcher = DispatcherQueue;
        _mouseShortcuts = new MouseShortcutListener(_hwnd, QueueMouseShortcut);
        RootGrid.LayoutUpdated += (_, _) => UpdateMouseShortcutTargets();
        AppServices.Log($"Main window HWND acquired: 0x{_hwnd:X}.");
        _presenter = AppWindow.Presenter as OverlappedPresenter;
        _presenter?.SetBorderAndTitleBar(hasBorder: true, hasTitleBar: false);
        _windowSnap = new WindowSnapController(AppWindow, TitleDragRegion, CaptionButtons, MaximizeButton);
        var settings = AppServices.Settings.Current;
        AlwaysOnTopButton.IsChecked = settings.WindowAlwaysOnTop;
        ApplyAlwaysOnTop();
        AppWindow.Resize(new SizeInt32(settings.WindowWidth, settings.WindowHeight));
        RestoreWindowPosition(settings);
        _lastNormalSize = AppWindow.Size;
        _lastNormalPosition = AppWindow.Position;
        _lastObservedSize = AppWindow.Size;
        _lastObservedPosition = AppWindow.Position;
        AppWindow.Changed += OnAppWindowChanged;
        BrowserHost.SizeChanged += (_, _) => InitializeSplitWidths();
        if (settings.WindowMaximized)
        {
            _presenter?.Maximize();
            _isFullScreen = true;
        }
        WindowInterop.SetOpacity(_hwnd, AppServices.Settings.Current.WindowOpacity);
        AppServices.Log("Main window native styling completed.");

        SplitButton.IsChecked = AppServices.Settings.Current.StartInSplitView;
        SetSplitView(SplitButton.IsChecked == true);
        ApplyAppearance();
        RefreshPinnedBookmarks();
        RootGrid.Loaded += (_, _) => UpdateBookmarkBar();
        RootGrid.Loaded += CheckForUpdatesOnStartup;
        AppServices.Extensions.Changed += OnExtensionsChanged;
        AppServices.Extensions.UserScriptMessageHandler = ForwardExtensionUserScriptMessageAsync;
        RefreshExtensionButtons();
        _systemUiSettings.ColorValuesChanged += OnSystemColorsChanged;

        RegisterBossKeys();

        Closed += (_, _) =>
        {
            _sidebarMenuLayer.Dispose();
            CompositionTarget.Rendering -= ApplyPendingSectionDivider;
            _startupUpdateCancellation.Cancel();
            _startupUpdateDialog?.Hide();
            _startupUpdateCancellation.Dispose();
            _sidebarMinimumSize.Dispose();
            AppServices.Debug("Main window closing.");
            _profileManagerWindow?.Close();
            _windowSnap.Dispose();
            _mouseShortcuts.Dispose();
            _windowKeyboardShortcuts.Dispose();
            DisposeBossKeys();
            _systemUiSettings.ColorValuesChanged -= OnSystemColorsChanged;
            AppServices.Extensions.Changed -= OnExtensionsChanged;
            _extensionHostClosed = true;
            TarouNotificationAudio.PlayRequested -= OnTarouNotificationSound;
            _notificationAudioView?.Close();
            BrowserPopupService.ExtensionWindowEvent -= OnExtensionWindowEvent;
            _extensionVisualTimer?.Stop();
            AppServices.Extensions.UserScriptMessageHandler = null;
            _captureHelperView?.Close();
            foreach (var controller in _extensionControllers.Values) controller.View.Close();
            _extensionControllers.Clear();
            foreach (var entry in AppServices.Settings.Current.Extensions) BrowserPopupService.CloseExtensionWindows(entry.ExtensionId);
            _settingsWindow?.Close();
            _welcomeWindow?.Close();
            _aboutWindow?.Close();
            _floatingBookmarks?.Close();
            BrowserPopupService.CloseTarouPanels();
            SaveWindowState();
        };
        PrimaryBrowser.StatusChanged += (_, status) => StatusText.Text = status;
        SecondaryBrowser.StatusChanged += (_, status) => StatusText.Text = $"副窗口：{status}";
        PrimaryBrowser.GameSizeChanged += FitWindowToGameContent;
        SecondaryBrowser.GameSizeChanged += FitWindowToGameContent;
        PrimaryBrowser.IdentityDialogVisibilityChanged += OnIdentityDialogVisibilityChanged;
        SecondaryBrowser.IdentityDialogVisibilityChanged += OnIdentityDialogVisibilityChanged;
        PrimaryBrowser.Activated += (_, _) => _activePane = PrimaryBrowser;
        SecondaryBrowser.Activated += (_, _) => _activePane = SecondaryBrowser;
        PrimaryBrowser.ShortcutPressed += OnShortcutPressed;
        SecondaryBrowser.ShortcutPressed += OnShortcutPressed;
    }

    private void ApplyColorfulSidebarIcons()
    {
        AccountsButton.Content = ColorfulIcons.Create(SidebarIconKind.Accounts);
        NewWindowButton.Content = ColorfulIcons.Create(SidebarIconKind.NewWindow);
        BookmarksButton.Content = ColorfulIcons.Create(SidebarIconKind.Bookmarks);
        AddBookmarkButton.Content = ColorfulIcons.Create(SidebarIconKind.Favorite);
        OverflowBookmarksButton.Content = ColorfulIcons.Create(SidebarIconKind.More);
        SplitButton.Content = ColorfulIcons.Create(SidebarIconKind.Split);
        FitGameButton.Content = ColorfulIcons.Create(SidebarIconKind.Fit);
        AlwaysOnTopButton.Content = ColorfulIcons.Create(SidebarIconKind.Pin);
        SettingsButton.Content = ColorfulIcons.Create(SidebarIconKind.Settings);
        MoreButton.Content = ColorfulIcons.Create(SidebarIconKind.More);
        BackButton.Content = ColorfulIcons.Create(SidebarIconKind.Back);
        ReloadButton.Content = ColorfulIcons.Create(SidebarIconKind.Reload);
        HomeButton.Content = ColorfulIcons.Create(SidebarIconKind.Home);
        QuickAccessButton.Content = ColorfulIcons.Create(SidebarIconKind.QuickAccess);
        EmbeddedBookmarksButton.Content = ColorfulIcons.Create(SidebarIconKind.Bookmarks);
        EmbeddedAddBookmarkButton.Content = ColorfulIcons.Create(SidebarIconKind.Favorite);
    }

    private BrowserPane ActiveBrowser => _activePane?.Visibility == Visibility.Visible ? _activePane :
        PrimaryBrowser.Visibility == Visibility.Visible ? PrimaryBrowser : SecondaryBrowser;

    private double SidebarScale => AppServices.Settings.Current.SidebarWidth / 34d;
    private static double BookmarkScale => AppServices.Settings.Current.BookmarkBarScale;

    private void ScaleSidebarButton(Control button, double iconSize = 16)
    {
        if (button.Tag is ExtensionActionVisualTag) iconSize = 20;
        button.Width = button.Height = 24 * SidebarScale;
        button.Margin = new Thickness(0, 0, 0, SidebarScale);
        button.CornerRadius = new CornerRadius(5 * SidebarScale);
        if (button is ContentControl { Content: FrameworkElement icon })
        {
            if (icon is not Viewbox)
            {
                ((ContentControl)button).Content = null;
                icon = new Viewbox { Child = icon };
                ((ContentControl)button).Content = icon;
            }
            icon.Width = icon.Height = iconSize * SidebarScale;
        }
    }

    private void ApplyAppearance()
    {
        var settings = AppServices.Settings.Current;
        AppearanceService.Apply(settings, RootGrid);
        LocalizationService.Apply(RootGrid, settings.Language);
        AppearanceService.ApplyBackdrop(this, settings);
        LeftBodyColumn.Width = settings.SidebarOnLeft ? new GridLength(settings.SidebarWidth) : new GridLength(1, GridUnitType.Star);
        RightBodyColumn.Width = settings.SidebarOnLeft ? new GridLength(1, GridUnitType.Star) : new GridLength(settings.SidebarWidth);
        foreach (var button in new Control[] { BookmarksButton, AddBookmarkButton, OverflowBookmarksButton,
            AccountsButton, SplitButton, FitGameButton, AlwaysOnTopButton, NewWindowButton, SettingsButton,
            MoreButton, QuickAccessButton, BackButton, ReloadButton, HomeButton }) ScaleSidebarButton(button);
        foreach (var button in _toolButtons.Where(x => x.Key.StartsWith("extension:")).Select(x => x.Value)) ScaleSidebarButton(button, 14);
        BookmarkSection.Margin = new Thickness(0, 3 * SidebarScale, 0, 3 * SidebarScale);
        FunctionSection.Margin = new Thickness(0, 3 * SidebarScale, 0, 0);
        SystemSection.Margin = new Thickness(0, 3 * SidebarScale, 0, 4 * SidebarScale);
        Grid.SetColumn(SidebarHost, settings.SidebarOnLeft ? 0 : 1);
        Grid.SetColumn(BrowserHost, settings.SidebarOnLeft ? 1 : 0);
        SidebarHost.BorderThickness = settings.SidebarOnLeft ? new Thickness(0, 0, 1, 0) : new Thickness(1, 0, 0, 0);
        ApplyBookmarkSectionLayout();
        var placement = SidebarFlyoutPlacement;
        BookmarksFlyout.Placement = placement;
        OverflowBookmarksFlyout.Placement = placement;
        MoreFlyout.Placement = placement;
        AccountsFlyout.Placement = placement;
        BrowserPopupService.RefreshAppearance();
        _aboutWindow?.RefreshAppearance();
        _profileManagerWindow?.RefreshAppearance();
        _floatingBookmarks?.RefreshAppearance();
        _floatingBookmarks?.RefreshBookmarks();
    }

    private void UpdateBookmarkBar()
    {
        ApplyBookmarkSectionLayout();
        var mode = AppServices.Settings.Current.BookmarkBarMode;
        EmbeddedBookmarkBar.Visibility = mode is BookmarkBarMode.Top or BookmarkBarMode.Bottom
            ? Visibility.Visible : Visibility.Collapsed;
        Grid.SetRow(EmbeddedBookmarkBar, mode == BookmarkBarMode.Bottom ? 2 : 0);
        EmbeddedBookmarkBar.BorderThickness = mode == BookmarkBarMode.Bottom
            ? new Thickness(0, 1, 0, 0) : new Thickness(0, 0, 0, 1);
        if (mode == BookmarkBarMode.Floating)
        {
            if (_floatingBookmarks is null)
            {
                _floatingBookmarks = new FloatingBookmarkWindow(this);
                _floatingBookmarks.Closed += (_, _) => _floatingBookmarks = null;
                _floatingBookmarks.Activate();
            }
            _floatingBookmarks.RefreshAppearance();
            _floatingBookmarks.RefreshBookmarks();
        }
        else if (_floatingBookmarks is not null)
        {
            _floatingBookmarks.Close();
            _floatingBookmarks = null;
        }
        RefreshEmbeddedBookmarks();
        RefreshPinnedBookmarks();
    }

    private FlyoutPlacementMode SidebarFlyoutPlacement => AppServices.Settings.Current.SidebarOnLeft
        ? FlyoutPlacementMode.LeftEdgeAlignedTop : FlyoutPlacementMode.RightEdgeAlignedTop;

    private FlyoutPlacementMode FloatingBookmarkFlyoutPlacement =>
        _floatingBookmarks?.CurrentDockSide switch
        {
            TarouDockMode.Left => FlyoutPlacementMode.LeftEdgeAlignedTop,
            TarouDockMode.Right => FlyoutPlacementMode.RightEdgeAlignedTop,
            _ => AppServices.Settings.Current.BookmarkFloatSide switch
        {
            BookmarkFloatSide.Left => FlyoutPlacementMode.LeftEdgeAlignedTop,
            BookmarkFloatSide.Right => FlyoutPlacementMode.RightEdgeAlignedTop,
            _ => AppServices.Settings.Current.SidebarOnLeft
                ? FlyoutPlacementMode.RightEdgeAlignedTop : FlyoutPlacementMode.LeftEdgeAlignedTop
        }
        };

    private void OnSystemColorsChanged(UISettings sender, object args)
    {
        if (AppServices.Settings.Current.ColorMode != ColorMode.System) return;
        DispatcherQueue.TryEnqueue(ApplyAppearance);
    }

    private void ToggleWindowVisibility()
    {
        _windowVisible = !_windowVisible;
        if (_windowVisible) WindowInterop.SetVisible(_hwnd, true);
        SetCompanionWindowsVisible(_windowVisible);
        if (!_windowVisible) WindowInterop.SetVisible(_hwnd, false);
    }

    private void SetCompanionWindowsVisible(bool visible)
    {
        foreach (var window in new Window?[]
                 { _floatingBookmarks, _settingsWindow, _bookmarkManagerWindow, _welcomeWindow, _aboutWindow })
            if (window is not null)
                WindowInterop.SetVisible(WindowNative.GetWindowHandle(window), visible);
        BrowserPopupService.SetVisible(visible);
    }

    private void ApplyAlwaysOnTop()
    {
        var settings = AppServices.Settings.Current;
        if (_presenter is not null) _presenter.IsAlwaysOnTop = settings.WindowAlwaysOnTop;
        ToolTipService.SetToolTip(AlwaysOnTopButton,
            settings.WindowAlwaysOnTop
                ? "取消窗口置顶；右键设置太郎" : "窗口置顶；右键设置太郎");
        LocalizationService.Apply(RootGrid, settings.Language);
        _settingsWindow?.SetAlwaysOnTop(settings.WindowAlwaysOnTop);
        _profileManagerWindow?.SetAlwaysOnTop(settings.WindowAlwaysOnTop);
        _bookmarkManagerWindow?.SetAlwaysOnTop(settings.WindowAlwaysOnTop);
        _aboutWindow?.SetAlwaysOnTop(settings.WindowAlwaysOnTop);
        _floatingBookmarks?.SetAlwaysOnTop(settings.WindowAlwaysOnTop);
        _welcomeWindow?.SetAlwaysOnTop(settings.WindowAlwaysOnTop);
        BrowserPopupService.SetApplicationAlwaysOnTop(settings.WindowAlwaysOnTop,
            settings.TarouFollowAlwaysOnTop);
    }

    private async void AlwaysOnTopButton_OnClick(object sender, RoutedEventArgs e)
    {
        var settings = AppServices.Settings.Current;
        var previous = settings.WindowAlwaysOnTop;
        settings.WindowAlwaysOnTop = AlwaysOnTopButton.IsChecked == true;
        try
        {
            ApplyAlwaysOnTop();
            await AppServices.Settings.SaveAsync();
        }
        catch (Exception ex)
        {
            settings.WindowAlwaysOnTop = previous;
            AlwaysOnTopButton.IsChecked = previous;
            ApplyAlwaysOnTop();
            StatusText.Text = $"窗口置顶设置失败：{ex.Message}";
        }
    }

    private void AlwaysOnTopButton_OnRightTapped(object sender, RightTappedRoutedEventArgs e)
    {
        var menu = new MenuFlyout { Placement = SidebarFlyoutPlacement };
        var follow = new ToggleMenuFlyoutItem
        {
            Text = "太郎窗口一起置顶",
            IsChecked = AppServices.Settings.Current.TarouFollowAlwaysOnTop
        };
        follow.Click += async (_, _) =>
        {
            var settings = AppServices.Settings.Current;
            var previous = settings.TarouFollowAlwaysOnTop;
            settings.TarouFollowAlwaysOnTop = follow.IsChecked;
            try
            {
                ApplyAlwaysOnTop();
                await AppServices.Settings.SaveAsync();
            }
            catch (Exception ex)
            {
                settings.TarouFollowAlwaysOnTop = previous;
                ApplyAlwaysOnTop();
                StatusText.Text = $"太郎窗口置顶设置失败：{ex.Message}";
            }
        };
        menu.Items.Add(follow);
        LocalizationService.ApplyMenu(menu, AppServices.Settings.Current.Language);
        menu.ShowAt(AlwaysOnTopButton);
        e.Handled = true;
    }

    private async void OnShortcutPressed(object? sender, string gesture)
    {
        // The pane that received the key is the active pane. Ignore messages queued
        // by a pane that has since been hidden (for example after closing split view).
        if (sender is BrowserPane source)
        {
            if (source.Visibility != Visibility.Visible) return;
            _activePane = source;
        }
        var settings = AppServices.Settings.Current;
        var pressed = ShortcutService.Normalize(gesture);
        var binding = settings.ShortcutBindings.FirstOrDefault(x =>
            pressed.Equals(ShortcutService.Normalize(x.Gesture), StringComparison.OrdinalIgnoreCase));
        if (binding is null) return;
        var pane = ActiveBrowser;
        switch (binding.Action)
        {
            case ShortcutActions.Back: await pane.GoBackAsync(); break;
            case ShortcutActions.Forward: pane.GoForward(); break;
            case ShortcutActions.Reload: pane.Reload(); break;
            case ShortcutActions.Home: pane.Navigate(settings.HomeUrl); break;
            case ShortcutActions.QuickAccess: OpenQuickAccess(); break;
            case ShortcutActions.IncreaseOpacity:
                await SetBrowserOpacityAsync(settings.WindowOpacity - 0.1); break;
            case ShortcutActions.DecreaseOpacity:
                await SetBrowserOpacityAsync(settings.WindowOpacity + 0.1); break;
            case ShortcutActions.ToggleTransparency:
                await SetBrowserOpacityAsync(settings.WindowOpacity < 1 ? 1 : settings.LastTransparentOpacity); break;
            case ShortcutActions.Bookmark when settings.Bookmarks.FirstOrDefault(
                b => b.Id == binding.BookmarkId && !b.IsFolder) is { } bookmark:
                pane.Navigate(bookmark.Url); break;
        }
    }

    private void RegisterBossKeys()
    {
        UpdateMouseShortcutBindings();
        DisposeBossKeys();
        foreach (var gesture in AppServices.Settings.Current.ShortcutBindings
                     .Where(x => x.Action == ShortcutActions.BossKey).Select(x => x.Gesture))
        {
            try { _bossKeys.Add(new GlobalHotkey(_hwnd, gesture, ToggleWindowVisibility)); }
            catch (InvalidOperationException ex)
            {
                StatusText.Text = ex.Message;
                AppServices.Log(ex.Message);
            }
        }
    }

    private void DisposeBossKeys()
    {
        foreach (var hotkey in _bossKeys) hotkey.Dispose();
        _bossKeys.Clear();
    }

    private async Task SetBrowserOpacityAsync(double opacity)
    {
        var settings = AppServices.Settings.Current;
        var next = Math.Clamp(Math.Round(opacity, 2), 0.35, 1.0);
        if (Math.Abs(settings.WindowOpacity - next) < 0.001) return;
        settings.WindowOpacity = next;
        if (next < 1) settings.LastTransparentOpacity = next;
        WindowInterop.SetOpacity(_hwnd, next);
        BrowserPopupService.RefreshAppearance();
        _aboutWindow?.RefreshAppearance();
        _bookmarkManagerWindow?.RefreshAppearance();
        _profileManagerWindow?.RefreshAppearance();
        _floatingBookmarks?.RefreshAppearance();
        await AppServices.Settings.SaveAsync();
    }

    private async void BackButton_OnClick(object sender, RoutedEventArgs e) => await ActiveBrowser.GoBackAsync();
    private void ReloadButton_OnClick(object sender, RoutedEventArgs e) => ActiveBrowser.Reload();
    private void HomeButton_OnClick(object sender, RoutedEventArgs e) => ActiveBrowser.Navigate(AppServices.Settings.Current.HomeUrl);
    private void QuickAccessButton_OnClick(object sender, RoutedEventArgs e) => OpenQuickAccess();

    private void OpenQuickAccess()
    {
        var url = AppServices.Settings.Current.QuickAccessUrl;
        if (string.IsNullOrWhiteSpace(url))
        {
            ShowQuickAccessStatus("请先右键点击速达按钮，将当前网址设为速达网址。");
            return;
        }
        ActiveBrowser.Navigate(url);
    }

    private async void QuickAccessButton_OnRightTapped(object sender, RightTappedRoutedEventArgs e)
    {
        e.Handled = true;
        var uri = ActiveBrowser.CurrentUri;
        if (uri is null || uri.Scheme is not ("http" or "https"))
        {
            ShowQuickAccessStatus("当前页面没有可保存的 HTTP 或 HTTPS 网址。");
            return;
        }
        var settings = AppServices.Settings.Current;
        var previous = settings.QuickAccessUrl;
        settings.QuickAccessUrl = uri.AbsoluteUri;
        try
        {
            await AppServices.Settings.SaveAsync();
            ShowQuickAccessStatus(LocalizationService.Translate("速达网址已保存：", settings.Language) + uri.AbsoluteUri);
        }
        catch (Exception ex)
        {
            settings.QuickAccessUrl = previous;
            ShowQuickAccessStatus(LocalizationService.Translate("保存速达网址失败：", settings.Language) + ex.Message);
        }
    }

    private void ShowQuickAccessStatus(string message)
    {
        message = LocalizationService.Translate(message, AppServices.Settings.Current.Language);
        StatusText.Text = message;
        // The compact sidebar intentionally hides StatusText, so show actionable feedback here.
        new Flyout
        {
            Content = new TextBlock { Text = message, TextWrapping = TextWrapping.Wrap, MaxWidth = 320 }
        }.ShowAt(QuickAccessButton.Visibility == Visibility.Visible ? QuickAccessButton : MoreButton);
    }

    private bool ContainsClientPoint(FrameworkElement control, double x, double y)
    {
        // The native hook reports client coordinates, including the outer frame.
        var origin = control.TransformToVisual(RootFrame).TransformPoint(new Windows.Foundation.Point());
        return x >= origin.X && x < origin.X + control.ActualWidth &&
            y >= origin.Y && y < origin.Y + control.ActualHeight;
    }
    private void DevToolsButton_OnClick(object sender, RoutedEventArgs e) => ActiveBrowser.OpenDevTools();

    private void MoreFlyout_OnOpening(object sender, object e)
    {
        while (MoreFlyout.Items.Count > 2) MoreFlyout.Items.RemoveAt(2);
        var debugToggle = new MenuFlyoutItem
        {
            Text = LocalizationService.Translate(AppServices.DebugEnabled ? "关闭 Debug 模式" : "开启 Debug 模式",
                AppServices.Settings.Current.Language)
        };
        debugToggle.Click += DebugToggle_OnClick;
        MoreFlyout.Items.Add(debugToggle);
        var icons = new MenuFlyoutItem { Text = "图标管理" };
        icons.Click += async (_, _) => await ShowToolManagerAsync();
        MoreFlyout.Items.Add(icons);
        var hiddenActions = HiddenToolActions().ToList();
        if (hiddenActions.Count > 0)
        {
            MoreFlyout.Items.Add(new MenuFlyoutSeparator());
            foreach (var item in hiddenActions) MoreFlyout.Items.Add(item);
        }
        var pane = ActiveBrowser;
        if (pane.UserScriptMenuCommands.Count == 0) return;

        MoreFlyout.Items.Add(new MenuFlyoutSeparator());
        var scripts = new MenuFlyoutSubItem { Text = "用户脚本" };
        foreach (var command in pane.UserScriptMenuCommands)
        {
            var item = new MenuFlyoutItem { Text = $"{command.ScriptName} · {command.Caption}" };
            item.Click += (_, _) => pane.InvokeUserScriptMenuCommand(command);
            scripts.Items.Add(item);
        }
        MoreFlyout.Items.Add(scripts);
    }

    private async void DebugToggle_OnClick(object sender, RoutedEventArgs e)
    {
        var language = AppServices.Settings.Current.Language;
        try
        {
            if (!AppServices.DebugEnabled)
            {
                DebugLogService.Enable(AppServices.ConfigurationDirectory);
                AppServices.Debug($"Debug mode enabled; profile={AppServices.ProfileName}; OS={Environment.OSVersion}; runtime={Environment.Version}.");
                StatusText.Text = LocalizationService.Translate("Debug 模式已开启，将持续记录到手动关闭。", language);
                return;
            }

            var path = DebugLogService.Disable(AppServices.ConfigurationDirectory);
            var dialog = new ContentDialog
            {
                XamlRoot = RootGrid.XamlRoot,
                Title = "Debug 模式已关闭",
                Content = $"{LocalizationService.Translate("Debug 日志已保存于：", language)}\n{path}",
                PrimaryButtonText = "打开文件",
                SecondaryButtonText = "打开所在文件夹",
                CloseButtonText = "关闭"
            };
            LocalizationService.Apply(dialog, language);
            var result = await ShowBrowserDialogAsync(dialog);
            if (result == ContentDialogResult.Primary)
                Process.Start(new ProcessStartInfo(path) { UseShellExecute = true });
            else if (result == ContentDialogResult.Secondary)
                Process.Start(new ProcessStartInfo(Path.GetDirectoryName(path)!) { UseShellExecute = true });
        }
        catch (Exception ex)
        {
            AppServices.Log($"Debug mode toggle failed: {ex}");
            StatusText.Text = LocalizationService.Translate("Debug 操作失败：", language) + ex.Message;
        }
    }

    private async void FitGameButton_OnClick(object sender, RoutedEventArgs e)
    {
        var fitted = await FitVisibleGamePanesAsync();
        StatusText.Text = fitted ? "已重新适配游戏画面" : "当前页面没有可适配的游戏画面";
    }

    private async Task<bool> FitVisibleGamePanesAsync()
    {
        _fittingOnDemand = true;
        ++_fitRevision;
        try
        {
            var primary = PrimaryBrowser.Visibility == Visibility.Visible && await PrimaryBrowser.ReapplyGameCropAsync();
            var secondary = SecondaryBrowser.Visibility == Visibility.Visible && await SecondaryBrowser.ReapplyGameCropAsync();
            var bothVisible = PrimaryBrowser.Visibility == Visibility.Visible &&
                              SecondaryBrowser.Visibility == Visibility.Visible;
            var ready = bothVisible ? primary && secondary : primary || secondary;
            if (ready) ResizeToKnownGameWidths(requireBothInSplit: bothVisible, explicitRequest: true);
            return ready;
        }
        catch (Exception ex)
        {
            AppServices.Log($"Could not reapply game crop: {ex}");
            return false;
        }
        finally
        {
            _fittingOnDemand = false;
        }
    }

    private void CloseButton_OnClick(object sender, RoutedEventArgs e) => Close();

    private void MinimizeButton_OnClick(object sender, RoutedEventArgs e)
    {
        if (_isFullScreen)
        {
            ExitFullScreen();
        }

        _presenter?.Minimize();
    }

    private void MaximizeButton_OnClick(object sender, RoutedEventArgs e) => ToggleFullScreen();

    private void RememberNormalSize()
    {
        if (_identityDialogPanes.Count == 0 && !_isFullScreen && _presenter?.State == OverlappedPresenterState.Restored)
        {
            _lastNormalSize = AppWindow.Size;
            _lastNormalPosition = AppWindow.Position;
        }
    }

    private void OnIdentityDialogVisibilityChanged(object? sender, bool visible)
    {
        if (sender is not BrowserPane pane) return;
        if (visible)
        {
            if (!_identityDialogPanes.Add(pane) || _identityDialogPanes.Count != 1) return;
            ++_fitRevision;
            if (_isFullScreen || _presenter?.State != OverlappedPresenterState.Restored) return;
            var work = DisplayArea.GetFromWindowId(AppWindow.Id, DisplayAreaFallback.Nearest).WorkArea;
            var scale = RootGrid.XamlRoot?.RasterizationScale ?? 1;
            var minimumWidth = Math.Min(work.Width, (int)Math.Ceiling(1000 * scale));
            if (AppWindow.Size.Width >= minimumWidth) return;
            _identityOriginalSize = AppWindow.Size;
            _identityOriginalPosition = AppWindow.Position;
            _identityExpandedWidth = minimumWidth;
            var x = Math.Clamp(AppWindow.Position.X, work.X, work.X + work.Width - minimumWidth);
            AppWindow.MoveAndResize(new RectInt32(x, AppWindow.Position.Y, minimumWidth, AppWindow.Size.Height));
            return;
        }
        if (!_identityDialogPanes.Remove(pane) || _identityDialogPanes.Count != 0) return;
        if (_identityOriginalSize is not { } original) return;
        var originalPosition = _identityOriginalPosition;
        _identityOriginalSize = null;
        _identityOriginalPosition = null;
        // Keep a size the user changed manually while the account prompt was visible.
        if (AppWindow.Size.Width != _identityExpandedWidth)
        {
            RememberNormalSize();
            return;
        }
        if (originalPosition is { } position)
            AppWindow.MoveAndResize(new RectInt32(position.X, position.Y, original.Width, original.Height));
        else AppWindow.Resize(original);
        RememberNormalSize();
    }

    private void RestoreWindowPosition(AppSettings settings)
    {
        if (settings.WindowX is not { } x || settings.WindowY is not { } y) return;
        var area = DisplayArea.GetFromRect(new RectInt32(x, y, settings.WindowWidth, settings.WindowHeight),
            DisplayAreaFallback.Nearest).WorkArea;
        var width = Math.Min(AppWindow.Size.Width, area.Width);
        var height = Math.Min(AppWindow.Size.Height, area.Height);
        AppWindow.MoveAndResize(new RectInt32(
            Math.Clamp(x, area.X, area.X + area.Width - width),
            Math.Clamp(y, area.Y, area.Y + area.Height - height), width, height));
    }

    private async void FitWindowToGameContent(object? sender, GameSizeChangedEventArgs e)
    {
        var alwaysFit = e.AlwaysFit || _splitFitRequested;
        if ((!alwaysFit && !AppServices.Settings.Current.AutoCropGameContentOnPageLoad) ||
            _fittingOnDemand || _identityDialogPanes.Count != 0) return;
        var revision = ++_fitRevision;
        await Task.Delay(650);
        if ((!alwaysFit && !AppServices.Settings.Current.AutoCropGameContentOnPageLoad) ||
            revision != _fitRevision || _fittingOnDemand) return;

        // Navigation and split-view resizing can invalidate a pane's cached viewport
        // without changing its game-content width. Measure both live WebViews at the
        // same host size so a new value from one pane is never combined with stale
        // dimensions from the other.
        if (!await ReapplyVisibleGameCropsAsync() || revision != _fitRevision) return;
        var primaryWidth = PrimaryBrowser.LastGameContentWidth;
        var secondaryWidth = SecondaryBrowser.LastGameContentWidth;
        await Task.Delay(200);
        if ((!alwaysFit && !AppServices.Settings.Current.AutoCropGameContentOnPageLoad) ||
            revision != _fitRevision || _fittingOnDemand || !await ReapplyVisibleGameCropsAsync() ||
            revision != _fitRevision) return;
        if (PrimaryBrowser.Visibility == Visibility.Visible &&
            Math.Abs((PrimaryBrowser.LastGameContentWidth ?? 0) - (primaryWidth ?? 0)) > 1.5) return;
        if (SecondaryBrowser.Visibility == Visibility.Visible &&
            Math.Abs((SecondaryBrowser.LastGameContentWidth ?? 0) - (secondaryWidth ?? 0)) > 1.5) return;
        ResizeToKnownGameWidths(requireBothInSplit: true);
        _splitFitRequested = false;
    }

    private async Task<bool> ReapplyVisibleGameCropsAsync()
    {
        try
        {
            if (PrimaryBrowser.Visibility == Visibility.Visible && !await PrimaryBrowser.ReapplyGameCropAsync())
                return false;
            if (SecondaryBrowser.Visibility == Visibility.Visible && !await SecondaryBrowser.ReapplyGameCropAsync())
                return false;
            return true;
        }
        catch (Exception ex)
        {
            AppServices.Log($"Could not measure game panes during automatic fit: {ex}");
            return false;
        }
    }

    private void ResizeToKnownGameWidths(bool requireBothInSplit, bool explicitRequest = false)
    {
        if (_identityDialogPanes.Count != 0) return;
        if (RootGrid.XamlRoot is null) return;
        // The WebViews were measured at this size. In full screen or maximized mode,
        // restoring first would mix their old viewport widths with the smaller
        // restored host width and collapse a two-pane window to roughly one pane.
        var measuredHostWidth = AppWindow.Size.Width;
        var measuredScale = RootGrid.XamlRoot.RasterizationScale;
        var measuredLeftPaneDip = _splitLeftWidthDip;
        var measuredRightPaneDip = _splitRightWidthDip;
        if (explicitRequest)
        {
            if (_isFullScreen) ExitFullScreen();
            if (_presenter?.State == OverlappedPresenterState.Maximized) _presenter.Restore();
        }
        else if (_isFullScreen || _presenter?.State != OverlappedPresenterState.Restored) return;
        if (_presenter?.State != OverlappedPresenterState.Restored) return;
        if (requireBothInSplit && SplitButton.IsChecked == true &&
            (PrimaryBrowser.LastGameContentWidth is null || SecondaryBrowser.LastGameContentWidth is null)) return;

        var scale = explicitRequest ? measuredScale : RootGrid.XamlRoot.RasterizationScale;
        var primaryCorrectionDip = 0d;
        var secondaryCorrectionDip = 0d;
        if (PrimaryBrowser.Visibility == Visibility.Visible &&
            PrimaryBrowser.LastGameContentWidth is { } primaryContent &&
            PrimaryBrowser.LastGameViewportWidth is { } primaryViewport)
            primaryCorrectionDip = (primaryContent - primaryViewport) * PrimaryBrowser.ActualWidth / primaryViewport;
        if (SecondaryBrowser.Visibility == Visibility.Visible &&
            SecondaryBrowser.LastGameContentWidth is { } secondaryContent &&
            SecondaryBrowser.LastGameViewportWidth is { } secondaryViewport)
            secondaryCorrectionDip = (secondaryContent - secondaryViewport) * SecondaryBrowser.ActualWidth / secondaryViewport;
        var correctionDip = primaryCorrectionDip + secondaryCorrectionDip;
        // Measure the deficit inside each live WebView. Fixed sidebar/window-border
        // allowances vary with DPI and can alternately leave black space or clip content.
        var targetWidth = (explicitRequest ? measuredHostWidth : AppWindow.Size.Width) +
                          (int)Math.Round(correctionDip * scale);
        targetWidth = Math.Clamp(targetWidth, (int)Math.Ceiling(180 * scale), 4096);
        var visiblePanes = (PrimaryBrowser.Visibility == Visibility.Visible ? 1 : 0) +
                           (SecondaryBrowser.Visibility == Visibility.Visible ? 1 : 0);
        if (!explicitRequest && targetWidth > AppWindow.Size.Width &&
            targetWidth - AppWindow.Size.Width <= 16 * visiblePanes * scale) return;
        if (SplitButton.IsChecked == true && measuredLeftPaneDip > 0 && measuredRightPaneDip > 0)
        {
            var leftCorrectionDip = _primaryOnLeft ? primaryCorrectionDip : secondaryCorrectionDip;
            // Apply each pane's own measured deficit even when the two changes cancel out.
            var targetPaneTotalDip = measuredLeftPaneDip + measuredRightPaneDip +
                                     (targetWidth - measuredHostWidth) / scale;
            SetSplitWidths(measuredLeftPaneDip + leftCorrectionDip, targetPaneTotalDip);
        }
        if (Math.Abs(targetWidth - AppWindow.Size.Width) >= 3)
        {
            if (SplitButton.IsChecked == true && _splitLeftWidthDip > 0)
                _pendingSplitFitWidth = targetWidth;
            AppWindow.Resize(new SizeInt32(targetWidth, AppWindow.Size.Height));
        }
    }

    private void OnAppWindowChanged(AppWindow sender, AppWindowChangedEventArgs args)
    {
        _isFullScreen = _presenter?.State == OverlappedPresenterState.Maximized;
        var size = AppWindow.Size;
        var position = AppWindow.Position;
        if (size.Width != _lastObservedSize.Width || size.Height != _lastObservedSize.Height)
        {
            if (size.Width != _lastObservedSize.Width && SplitButton.IsChecked == true &&
                _splitLeftWidthDip > 0 && RootGrid.XamlRoot is { } xamlRoot)
            {
                if (_pendingSplitFitWidth == size.Width)
                    _pendingSplitFitWidth = null;
                else
                {
                    _pendingSplitFitWidth = null;
                    var delta = (size.Width - _lastObservedSize.Width) / xamlRoot.RasterizationScale;
                    var leftEdgeMoved = position.X != _lastObservedPosition.X;
                    var total = _splitLeftWidthDip + _splitRightWidthDip + delta;
                    SetSplitWidths(leftEdgeMoved ? _splitLeftWidthDip + delta : _splitLeftWidthDip, total);
                }
            }
            _lastObservedSize = size;
        }
        _lastObservedPosition = position;

        RememberNormalSize();
    }

    private void SaveWindowState()
    {
        try
        {
            RememberNormalSize();
            var settings = AppServices.Settings.Current;
            settings.WindowWidth = _lastNormalSize.Width;
            settings.WindowHeight = _lastNormalSize.Height;
            settings.WindowX = _lastNormalPosition.X;
            settings.WindowY = _lastNormalPosition.Y;
            settings.WindowMaximized = _presenter?.State == OverlappedPresenterState.Maximized;
            AppServices.Settings.Save();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            AppServices.Log($"Could not save window state: {ex.Message}");
        }
        finally
        {
            AppWindow.Changed -= OnAppWindowChanged;
            DisposeBossKeys();
        }
    }

    private void ToggleFullScreen()
    {
        if (_isFullScreen || _presenter?.State == OverlappedPresenterState.Maximized)
        {
            ExitFullScreen();
            return;
        }

        _presenter?.Maximize();
        _isFullScreen = true;
    }

    private void ExitFullScreen()
    {
        _presenter?.Restore();
        _isFullScreen = false;
    }

    private void PrimaryBrowser_OnAddressChanged(object? sender, Uri? uri)
    {
        if (uri is not null)
        {
            StatusText.Text = uri.Host;
        }
    }

    private async void SplitButton_OnClick(object sender, RoutedEventArgs e)
    {
        var enabled = SplitButton.IsChecked == true;
        var transition = ++_splitTransitionRevision;
        ++_fitRevision;
        SplitViewSizing.InitialFit? initialFit = null;
        if (enabled && (PrimaryBrowser.Visibility != Visibility.Visible || SecondaryBrowser.Visibility != Visibility.Visible))
        {
            var source = ActiveBrowser;
            var measuredWindowWidth = AppWindow.Size.Width;
            var measuredPaneWidth = source.ActualWidth;
            var scale = RootGrid.XamlRoot?.RasterizationScale ?? 1;
            try
            {
                // Measure before halving the viewport: mobile layouts may adapt immediately.
                if (await source.ReapplyGameCropAsync() && source.LastGameContentWidth is { } content &&
                    source.LastGameViewportWidth is { } viewport && AppWindow.Size.Width == measuredWindowWidth &&
                    !_isFullScreen && _presenter?.State == OverlappedPresenterState.Restored)
                    initialFit = SplitViewSizing.Measure(measuredWindowWidth, measuredPaneWidth, content, viewport, scale, 8);
            }
            catch (Exception ex) { AppServices.Log($"Could not measure game before opening split view: {ex}"); }
            if (transition != _splitTransitionRevision || SplitButton.IsChecked != true) return;
            _splitFitRequested = initialFit is not null || source.CurrentUri?.Host == "game.granbluefantasy.jp";
            if (initialFit is { } fit)
            {
                _pendingSplitFitWidth = fit.WindowWidth;
                AppWindow.Resize(new SizeInt32(fit.WindowWidth, AppWindow.Size.Height));
            }
        }
        AppServices.Settings.Current.StartInSplitView = enabled;
        SetSplitView(enabled);
        if (initialFit is { } measuredFit)
            SetSplitWidths(measuredFit.PaneTotalDip / 2, measuredFit.PaneTotalDip);
        if (enabled && _splitFitRequested)
            FitWindowToGameContent(this, new GameSizeChangedEventArgs(alwaysFit: true));
        _ = AppServices.Settings.SaveAsync();
        StatusText.Text = enabled ? "双窗已开启" : "双窗已关闭";
    }

    private void SetSplitView(bool enabled)
    {
        var wasSplit = PrimaryBrowser.Visibility == Visibility.Visible &&
                       SecondaryBrowser.Visibility == Visibility.Visible;
        var source = !wasSplit ? ActiveBrowser : null;
        var newPane = source == PrimaryBrowser ? SecondaryBrowser : PrimaryBrowser;
        var newPaneAddress = source?.CurrentUri?.AbsoluteUri ?? AppServices.Settings.Current.HomeUrl;
        if (!enabled)
        {
            ++_splitTransitionRevision;
            ++_fitRevision;
            _splitFitRequested = false;
            _pendingSplitFitWidth = null;
            _splitLeftWidthDip = 0;
            _splitRightWidthDip = 0;
            PrimaryColumn.Width = new GridLength(1, GridUnitType.Star);
        }
        else if (!wasSplit)
        {
            // Start with equal columns; capture their laid-out widths once the host is ready.
            PrimaryColumn.Width = new GridLength(1, GridUnitType.Star);
        }
        SecondaryColumn.Width = enabled ?
            wasSplit && _splitRightWidthDip > 0 ? new GridLength(_splitRightWidthDip) : new GridLength(1, GridUnitType.Star)
            : new GridLength(0);
        DividerColumn.Width = enabled ? new GridLength(8) : new GridLength(0);
        Grid.SetColumn(PrimaryBrowser, enabled ? (_primaryOnLeft ? 0 : 2) : 0);
        Grid.SetColumn(SecondaryBrowser, enabled ? (_primaryOnLeft ? 2 : 0) : 0);
        var single = _activePane ?? PrimaryBrowser;
        PrimaryBrowser.Visibility = enabled || single == PrimaryBrowser ? Visibility.Visible : Visibility.Collapsed;
        SecondaryBrowser.Visibility = enabled || single == SecondaryBrowser ? Visibility.Visible : Visibility.Collapsed;
        if (!enabled && single == SecondaryBrowser) Grid.SetColumn(SecondaryBrowser, 0);

        if (enabled && !wasSplit)
        {
            _splitLeftWidthDip = 0;
            _splitRightWidthDip = 0;
            DispatcherQueue.TryEnqueue(InitializeSplitWidths);
            newPane.Navigate(newPaneAddress);
            if (newPane == SecondaryBrowser) _ = SecondaryBrowser.InitializeAsync();
        }
    }

    private void InitializeSplitWidths()
    {
        if (SplitButton.IsChecked != true || _splitLeftWidthDip > 0 || BrowserHost.ActualWidth <= 16) return;
        var paneWidth = (BrowserHost.ActualWidth - DividerColumn.Width.Value) / 2;
        SetSplitWidths(paneWidth, paneWidth * 2);
    }

    private void SetSplitWidths(double proposedLeft, double total)
    {
        if (SplitButton.IsChecked != true || total <= 0) return;
        var minimum = Math.Min(120, total / 2);
        _splitLeftWidthDip = Math.Clamp(proposedLeft, minimum, total - minimum);
        _splitRightWidthDip = total - _splitLeftWidthDip;
        PrimaryColumn.Width = new GridLength(_splitLeftWidthDip);
        SecondaryColumn.Width = new GridLength(_splitRightWidthDip);
    }

    private void SplitDivider_OnPointerPressed(object sender, PointerRoutedEventArgs e)
    {
        if (SplitButton.IsChecked != true ||
            !e.GetCurrentPoint(SplitDivider).Properties.IsLeftButtonPressed ||
            !WindowInterop.TryGetCursorPosition(out var cursor) ||
            !SplitDivider.CapturePointer(e.Pointer)) return;
        InitializeSplitWidths();
        _splitPointerId = e.Pointer.PointerId;
        _splitStartCursor = cursor;
        _splitStartLeftWidthDip = _splitLeftWidthDip;
        _splitStartRightWidthDip = _splitRightWidthDip;
        e.Handled = true;
    }

    private void SplitDivider_OnPointerMoved(object sender, PointerRoutedEventArgs e)
    {
        if (_splitPointerId != e.Pointer.PointerId) return;
        if (!e.GetCurrentPoint(SplitDivider).Properties.IsLeftButtonPressed)
        {
            StopSplitDragging(e.Pointer);
            return;
        }
        if (!WindowInterop.TryGetCursorPosition(out var cursor) || RootGrid.XamlRoot is null) return;
        var delta = (cursor.X - _splitStartCursor.X) / RootGrid.XamlRoot.RasterizationScale;
        SetSplitWidths(_splitStartLeftWidthDip + delta, _splitStartLeftWidthDip + _splitStartRightWidthDip);
        e.Handled = true;
    }

    private void SplitDivider_OnPointerReleased(object sender, PointerRoutedEventArgs e) => StopSplitDragging(e.Pointer);
    private void SplitDivider_OnPointerCanceled(object sender, PointerRoutedEventArgs e) => StopSplitDragging(e.Pointer);
    private void SplitDivider_OnPointerCaptureLost(object sender, PointerRoutedEventArgs e) => _splitPointerId = null;

    private void StopSplitDragging(Pointer pointer)
    {
        if (_splitPointerId != pointer.PointerId) return;
        _splitPointerId = null;
        SplitDivider.ReleasePointerCapture(pointer);
    }

    private void SplitButton_OnRightTapped(object sender, RightTappedRoutedEventArgs e)
    {
        var menu = new MenuFlyout { Placement = SidebarFlyoutPlacement };
        var swap = new MenuFlyoutItem { Text = LocalizationService.Translate("交换左右窗口", AppServices.Settings.Current.Language), IsEnabled = SplitButton.IsChecked == true };
        swap.Click += (_, _) =>
        {
            _primaryOnLeft = !_primaryOnLeft;
            SetSplitView(true);
        };
        menu.Items.Add(swap);
        foreach (var left in new[] { true, false })
        {
            var item = new MenuFlyoutItem { Text = LocalizationService.Translate(left ? "关闭左窗口" : "关闭右窗口", AppServices.Settings.Current.Language), IsEnabled = SplitButton.IsChecked == true };
            item.Click += (_, _) =>
            {
                _activePane = left == _primaryOnLeft ? SecondaryBrowser : PrimaryBrowser;
                SplitButton.IsChecked = false;
                AppServices.Settings.Current.StartInSplitView = false;
                SetSplitView(false);
                _ = AppServices.Settings.SaveAsync();
            };
            menu.Items.Add(item);
        }
        LocalizationService.ApplyMenu(menu, AppServices.Settings.Current.Language);
        menu.ShowAt(SplitButton);
        e.Handled = true;
    }

    private void PopulateBookmarkMenu(IList<MenuFlyoutItemBase> items, string? parentId)
    {
        foreach (var bookmark in AppServices.Settings.Current.Bookmarks.Where(x => x.ParentId == parentId))
            items.Add(CreateBookmarkMenuItem(bookmark));
    }

    private MenuFlyoutItemBase CreateBookmarkMenuItem(Bookmark bookmark)
    {
        if (bookmark.IsFolder)
        {
            var folder = new MenuFlyoutSubItem
            {
                Text = bookmark.Title,
                Icon = BookmarkVisuals.CreateMenuIcon(bookmark)
            };
            PopulateBookmarkMenu(folder.Items, bookmark.Id);
            return folder;
        }
        var item = new MenuFlyoutItem
        {
            Text = bookmark.Title,
            Icon = BookmarkVisuals.CreateMenuIcon(bookmark)
        };
        item.Click += (_, _) => ActiveBrowser.Navigate(bookmark.Url);
        item.RightTapped += (_, args) => ShowBookmarkContextMenu(item, bookmark, args);
        return item;
    }

    private string? _pinnedBookmarkLayoutSignature;
    private void RefreshPinnedBookmarks(bool layoutOnly = false)
    {
        if (!layoutOnly)
        {
            _floatingBookmarks?.RefreshBookmarks();
            RefreshEmbeddedBookmarks();
            _pinnedBookmarkLayoutSignature = null;
        }
        var pinned = SidebarBookmarks();
        if (AppServices.Settings.Current.BookmarkBarMode != BookmarkBarMode.Integrated)
        {
            _pinnedBookmarkLayoutSignature = null;
            _visiblePinnedCount = 0;
            PinnedBookmarksPanel.Children.Clear();
            return;
        }
        var capacity = AvailableBookmarkSlots();
        var signature = $"{capacity}:{SidebarScale}:{AppServices.Settings.Current.BookmarkDragReorderEnabled}:" + string.Join(',', pinned.Select(bookmark => bookmark.Id));
        if (layoutOnly && _pinnedBookmarkLayoutSignature == signature) return;
        _pinnedBookmarkLayoutSignature = signature;
        AddBookmarkButton.Visibility = capacity >= 3 || pinned.Count == 0
            ? Visibility.Visible : Visibility.Collapsed;
        var headerCount = AddBookmarkButton.Visibility == Visibility.Visible ? 2 : 1;
        var pinnedCapacity = Math.Max(0, capacity - headerCount);
        _visiblePinnedCount = capacity <= 2 && pinned.Count > 0 ? 0 :
            pinned.Count <= pinnedCapacity ? pinned.Count :
            Math.Max(0, pinnedCapacity - 1);
        PinnedBookmarksPanel.Children.Clear();
        foreach (var bookmark in pinned.Take(_visiblePinnedCount))
        {
            var content = new Grid
            {
                Background = new SolidColorBrush(Windows.UI.Color.FromArgb(0, 0, 0, 0)),
                CanDrag = AppServices.Settings.Current.BookmarkDragReorderEnabled
            };
            content.Children.Add(BookmarkVisuals.Create(bookmark, (int)Math.Round(16 * SidebarScale)));
            var button = new Border
            {
                Width = 24 * SidebarScale, Height = 24 * SidebarScale, Margin = new Thickness(0, 0, 0, SidebarScale),
                HorizontalAlignment = HorizontalAlignment.Center,
                CornerRadius = new CornerRadius(5 * SidebarScale),
                Background = new SolidColorBrush(Windows.UI.Color.FromArgb(0, 0, 0, 0)),
                BorderBrush = new SolidColorBrush(Windows.UI.Color.FromArgb(0, 0, 0, 0)),
                BorderThickness = new Thickness(1),
                Child = content, Tag = bookmark.Id,
                CanDrag = AppServices.Settings.Current.BookmarkDragReorderEnabled, AllowDrop = AppServices.Settings.Current.BookmarkDragReorderEnabled
            };
            ToolTipService.SetToolTip(button, bookmark.Title);
            ButtonDragStarter.Attach(button, ex => AppServices.Log($"Bookmark drag failed: {ex}"));
            if (bookmark.IsFolder)
            {
                var flyout = new MenuFlyout { Placement = SidebarFlyoutPlacement };
                PopulateBookmarkMenu(flyout.Items, bookmark.Id);
                button.Tapped += (_, _) => flyout.ShowAt(button);
            }
            else button.Tapped += (_, _) => ActiveBrowser.Navigate(bookmark.Url);
            button.RightTapped += (_, args) => ShowBookmarkContextMenu(button, bookmark, args);
            void StartDrag(DragStartingEventArgs args)
            {
                if (!AppServices.Settings.Current.BookmarkDragReorderEnabled) { args.Cancel = true; return; }
                args.Data.SetText(bookmark.Id);
                args.Data.RequestedOperation = DataPackageOperation.Move;
                AppServices.Log($"Sidebar bookmark drag started: {bookmark.Id}");
            }
            content.DragStarting += (_, args) => StartDrag(args);
            button.DragStarting += (_, args) => StartDrag(args);
            button.PointerEntered += (_, _) => button.Background = (Brush)Application.Current.Resources["ButtonHoverBrush"];
            button.PointerExited += (_, _) => button.Background = new SolidColorBrush(Windows.UI.Color.FromArgb(0, 0, 0, 0));
            button.DragOver += (_, args) =>
            {
                if (!AppServices.Settings.Current.BookmarkDragReorderEnabled || !args.DataView.Contains(StandardDataFormats.Text)) return;
                args.Handled = true;
                args.AcceptedOperation = DataPackageOperation.Move;
                var insertAfter = SidebarLayoutPolicy.InsertAfter(pinned.FirstOrDefault()?.Id == bookmark.Id, args.GetPosition(button).Y, button.ActualHeight);
                button.BorderBrush = (Brush)Application.Current.Resources["GranblueAccentBrush"];
                button.BorderThickness = insertAfter ? new Thickness(0, 0, 0, 2) : new Thickness(0, 2, 0, 0);
                args.DragUIOverride.IsCaptionVisible = args.DragUIOverride.IsGlyphVisible = false;
            };
            button.DragLeave += (_, _) => button.BorderThickness = new Thickness(0);
            button.Drop += async (_, args) =>
            {
                if (!AppServices.Settings.Current.BookmarkDragReorderEnabled || !args.DataView.Contains(StandardDataFormats.Text)) return;
                var deferral = args.GetDeferral();
                args.Handled = true;
                try
                {
                    var sourceId = await args.DataView.GetTextAsync();
                    var list = AppServices.Settings.Current.Bookmarks;
                    var source = list.FirstOrDefault(x => x.Id == sourceId);
                    if (source is null || source == bookmark) return;
                    source.ShowInSidebar = true;
                    list.Remove(source);
                    var insertAfter = SidebarLayoutPolicy.InsertAfter(pinned.FirstOrDefault()?.Id == bookmark.Id, args.GetPosition(button).Y, button.ActualHeight);
                    list.Insert(list.IndexOf(bookmark) + (insertAfter ? 1 : 0), source);
                    AppServices.Log($"Sidebar bookmark dropped: {source.Id} {(insertAfter ? "after" : "before")} {bookmark.Id}");
                    await AppServices.Settings.SaveAsync();
                    RefreshPinnedBookmarks();
                }
                finally { button.BorderThickness = new Thickness(0); deferral.Complete(); }
            };
            PinnedBookmarksPanel.Children.Add(button);
        }
        OverflowBookmarksButton.Visibility = pinned.Count > _visiblePinnedCount ? Visibility.Visible : Visibility.Collapsed;
    }

    private List<Bookmark> SidebarBookmarks() => AppServices.Settings.Current.Bookmarks.Where(x => x.ShowInSidebar).ToList();

    private static double EmbeddedBookmarkRowHeight => 24 * BookmarkScale;

    private FlyoutPlacementMode EmbeddedBookmarkFlyoutPlacement =>
        AppServices.Settings.Current.BookmarkBarMode == BookmarkBarMode.Top
            ? FlyoutPlacementMode.Bottom : FlyoutPlacementMode.Top;

    private void EmbeddedBookmarksButton_OnClick(object sender, RoutedEventArgs e) =>
        ShowFloatingBookmarkMenu(EmbeddedBookmarksButton, EmbeddedBookmarkFlyoutPlacement);

    private static string CompactBookmarkTitle(string title)
    {
        // Measure text elements so Latin titles use their real width and emoji/combining
        // sequences are never split. Reserve the sixth full-width cell for the ellipsis.
        var probe = new TextBlock { FontSize = 12 * BookmarkScale, FontWeight = Microsoft.UI.Text.FontWeights.Normal };
        var elements = System.Globalization.StringInfo.GetTextElementEnumerator(title);
        var visible = string.Empty;
        while (elements.MoveNext())
        {
            var next = visible + elements.GetTextElement();
            probe.Text = next;
            probe.Measure(new Windows.Foundation.Size(double.PositiveInfinity, double.PositiveInfinity));
            if (probe.DesiredSize.Width > 60 * BookmarkScale) return visible + "…";
            visible = next;
        }
        return visible;
    }

    private void RefreshEmbeddedBookmarks()
    {
        var settings = AppServices.Settings.Current;
        if (settings.BookmarkBarMode is not (BookmarkBarMode.Top or BookmarkBarMode.Bottom))
        {
            EmbeddedBookmarkBar.Visibility = Visibility.Collapsed;
            EmbeddedBookmarksPanel.Children.Clear();
            return;
        }

        var bookmarks = SidebarBookmarks();
        EmbeddedBookmarkBar.Visibility = Visibility.Visible;
        EmbeddedBookmarksPanel.Children.Clear();

        var full = settings.BookmarkEmbeddedDisplay == BookmarkFloatDisplay.Full;
        var availableWidth = EmbeddedBookmarkScroll.ActualWidth > 1
            ? EmbeddedBookmarkScroll.ActualWidth : Math.Max(24, BrowserHost.ActualWidth);
        var maxRows = Math.Clamp(settings.BookmarkEmbeddedMaxRows, 1, 3);

        EmbeddedBookmarkScroll.HorizontalScrollMode = maxRows == 1 ? ScrollMode.Enabled : ScrollMode.Disabled;
        EmbeddedBookmarkScroll.VerticalScrollMode = maxRows == 1 ? ScrollMode.Disabled : ScrollMode.Enabled;
        var row = 0;
        var x = 0d;
        foreach (var tool in new[] { EmbeddedBookmarksButton, EmbeddedAddBookmarkButton })
        {
            tool.Width = tool.Height = 22 * BookmarkScale;
            tool.Margin = new Thickness(BookmarkScale);
            tool.CornerRadius = new CornerRadius(5 * BookmarkScale);
            if (tool.Content is FrameworkElement icon) icon.Width = icon.Height = 16 * BookmarkScale;
        }
        AppendEmbeddedBookmarkButton(EmbeddedBookmarksButton, availableWidth, maxRows, ref x, ref row);
        AppendEmbeddedBookmarkButton(EmbeddedAddBookmarkButton, availableWidth, maxRows, ref x, ref row);

        for (var index = 0; index < bookmarks.Count; index++)
        {
            var bookmark = bookmarks[index];
            var content = new StackPanel
            {
                Orientation = Orientation.Horizontal, Spacing = 4 * BookmarkScale,
                Margin = full ? new Thickness(4 * BookmarkScale, 0, 4 * BookmarkScale, 0) : new Thickness(0),
                HorizontalAlignment = full ? HorizontalAlignment.Left : HorizontalAlignment.Center
            };
            content.Children.Add(BookmarkVisuals.Create(bookmark, (int)Math.Round(16 * BookmarkScale)));
            if (full) content.Children.Add(new TextBlock
            {
                Text = CompactBookmarkTitle(bookmark.Title), FontSize = 12 * BookmarkScale,
                FontWeight = Microsoft.UI.Text.FontWeights.Normal,
                Foreground = (Brush)Application.Current.Resources["PrimaryTextBrush"],
                VerticalAlignment = VerticalAlignment.Center,
                TextWrapping = TextWrapping.NoWrap,
                TextTrimming = TextTrimming.CharacterEllipsis, MaxWidth = 72 * BookmarkScale
            });
            var button = new Button
            {
                Style = (Style)Application.Current.Resources["SidebarButtonStyle"],
                Content = content, Width = full ? double.NaN : 22 * BookmarkScale, Height = 22 * BookmarkScale,
                MinWidth = 22 * BookmarkScale, MaxWidth = full ? Math.Max(22 * BookmarkScale,
                    Math.Min(102 * BookmarkScale, availableWidth - 4 * BookmarkScale)) : 22 * BookmarkScale,
                CornerRadius = new CornerRadius(5 * BookmarkScale),
                Margin = new Thickness((full ? 2 : 1) * BookmarkScale, BookmarkScale, (full ? 2 : 1) * BookmarkScale, BookmarkScale),
                HorizontalContentAlignment = full ? HorizontalAlignment.Left : HorizontalAlignment.Center
            };
            ToolTipService.SetToolTip(button, bookmark.Title);
            if (bookmark.IsFolder)
            {
                var flyout = new MenuFlyout
                {
                    Placement = EmbeddedBookmarkFlyoutPlacement
                };
                PopulateBookmarkMenu(flyout.Items, bookmark.Id);
                button.Click += (_, _) => flyout.ShowAt(button);
            }
            else button.Click += (_, _) => ActiveBrowser.Navigate(bookmark.Url);
            button.RightTapped += (_, args) => ShowBookmarkContextMenu(button, bookmark, args,
                EmbeddedBookmarkFlyoutPlacement);
            AppendEmbeddedBookmarkButton(button, availableWidth, maxRows, ref x, ref row);
        }
        var totalRows = row + 1;
        EmbeddedBookmarkBar.Height = Math.Min(maxRows, totalRows) * EmbeddedBookmarkRowHeight;
        EmbeddedBookmarksPanel.Width = maxRows == 1 ? x : availableWidth;
        // The border uses one pixel inside the bar; exclude it from the scroll extent.
        EmbeddedBookmarksPanel.Height = totalRows * EmbeddedBookmarkRowHeight - 1;
    }

    private void AppendEmbeddedBookmarkButton(Button button, double availableWidth, int maxRows, ref double x, ref int row)
    {
        EmbeddedBookmarksPanel.Children.Add(button);
        button.ApplyTemplate();
        button.Measure(new Windows.Foundation.Size(double.PositiveInfinity, EmbeddedBookmarkRowHeight));
        var itemWidth = button.DesiredSize.Width;
        if (maxRows > 1 && x > 0 && x + itemWidth > availableWidth)
        {
            row++;
            x = 0;
        }
        Canvas.SetLeft(button, x);
        Canvas.SetTop(button, row * EmbeddedBookmarkRowHeight);
        x += itemWidth;
    }

    private void EmbeddedBookmarkScroll_OnSizeChanged(object sender, SizeChangedEventArgs e)
    {
        if (Math.Abs(e.NewSize.Width - e.PreviousSize.Width) > 1)
            DispatcherQueue.TryEnqueue(RefreshEmbeddedBookmarks);
    }

    private void EmbeddedBookmarkScroll_OnPointerWheelChanged(object sender, PointerRoutedEventArgs e)
    {
        var delta = e.GetCurrentPoint(EmbeddedBookmarkScroll).Properties.MouseWheelDelta;
        if (delta == 0) return;
        var direction = Math.Sign(delta);
        if (AppServices.Settings.Current.BookmarkEmbeddedMaxRows == 1)
        {
            var step = (AppServices.Settings.Current.BookmarkEmbeddedDisplay == BookmarkFloatDisplay.Full ? 106 : 24) * BookmarkScale;
            EmbeddedBookmarkScroll.ChangeView(
                Math.Max(0, EmbeddedBookmarkScroll.HorizontalOffset - direction * step), null, null, true);
        }
        else
            EmbeddedBookmarkScroll.ChangeView(null,
                Math.Max(0, EmbeddedBookmarkScroll.VerticalOffset - direction * EmbeddedBookmarkRowHeight), null, true);
        e.Handled = true;
    }

    private int AvailableBookmarkSlots()
    {
        if (BookmarkSectionHost.ActualHeight <= 0) return int.MaxValue;
        return Math.Max(2, (int)Math.Floor((BookmarkSectionHost.ActualHeight - 6 * SidebarScale) / (25 * SidebarScale)));
    }

    private void BodyGrid_OnSizeChanged(object sender, SizeChangedEventArgs e)
    {
        if (AppServices.Settings.Current.BookmarkBarMode is BookmarkBarMode.Top or BookmarkBarMode.Bottom)
            DispatcherQueue.TryEnqueue(RefreshEmbeddedBookmarks);
        if (AppServices.Settings.Current.BookmarkBarMode != BookmarkBarMode.Integrated) return;
        DispatcherQueue.TryEnqueue(RefreshSidebarSections);
    }

    internal void OpenFloatingBookmark(Bookmark bookmark) => ActiveBrowser.Navigate(bookmark.Url);

    internal void ShowFloatingFolderMenu(FrameworkElement anchor, Bookmark folder)
    {
        var flyout = new MenuFlyout { Placement = FloatingBookmarkFlyoutPlacement };
        PopulateBookmarkMenu(flyout.Items, folder.Id);
        _floatingBookmarks?.HoldExpandedForMenu(flyout);
        LocalizationService.ApplyMenu(flyout, AppServices.Settings.Current.Language);
        flyout.ShowAt(anchor);
    }

    internal void ShowFloatingBookmarkMenu(FrameworkElement anchor, FlyoutPlacementMode? placement = null)
    {
        var flyout = new MenuFlyout { Placement = placement ?? FloatingBookmarkFlyoutPlacement };
        PopulateBookmarkMenu(flyout.Items, null);
        flyout.Items.Add(new MenuFlyoutSeparator());
        var manager = new MenuFlyoutItem { Text = LocalizationService.Translate("管理书签…", AppServices.Settings.Current.Language) };
        manager.Click += (_, _) => OpenBookmarkManager();
        flyout.Items.Add(manager);
        _floatingBookmarks?.HoldExpandedForMenu(flyout);
        LocalizationService.ApplyMenu(flyout, AppServices.Settings.Current.Language);
        flyout.ShowAt(anchor);
    }

    internal void ShowFloatingBookmarkOverflowMenu(FrameworkElement anchor, int visibleCount)
    {
        var flyout = new MenuFlyout { Placement = FloatingBookmarkFlyoutPlacement };
        foreach (var bookmark in SidebarBookmarks().Skip(visibleCount))
            flyout.Items.Add(CreateBookmarkMenuItem(bookmark));
        flyout.Items.Add(new MenuFlyoutSeparator());
        var manager = new MenuFlyoutItem { Text = LocalizationService.Translate("管理书签…", AppServices.Settings.Current.Language) };
        manager.Click += (_, _) => OpenBookmarkManager();
        flyout.Items.Add(manager);
        _floatingBookmarks?.HoldExpandedForMenu(flyout);
        LocalizationService.ApplyMenu(flyout, AppServices.Settings.Current.Language);
        flyout.ShowAt(anchor);
    }

    internal void AddFloatingBookmark()
    {
        if (ActiveBrowser.CurrentUri is { } uri)
            OpenBookmarkManager(new Bookmark { Title = uri.Host, Url = uri.AbsoluteUri, ShowInSidebar = true });
    }

    internal void ShowFloatingBookmarkContextMenu(FrameworkElement anchor, Bookmark bookmark,
        RightTappedRoutedEventArgs args) => ShowBookmarkContextMenu(anchor, bookmark, args,
            FloatingBookmarkFlyoutPlacement);

    internal void FloatingBookmarksChanged()
    {
        RefreshPinnedBookmarks();
        _bookmarkManagerWindow?.RefreshBookmarks();
    }

    internal async Task PinFloatingBookmarkAsync(string id)
    {
        var list = AppServices.Settings.Current.Bookmarks;
        var bookmark = list.FirstOrDefault(x => x.Id == id);
        if (bookmark is null) return;
        var firstVisible = list.FirstOrDefault(x => x.ShowInSidebar && x != bookmark);
        bookmark.ShowInSidebar = true;
        list.Remove(bookmark);
        list.Insert(firstVisible is null ? 0 : list.IndexOf(firstVisible), bookmark);
        await AppServices.Settings.SaveAsync();
        FloatingBookmarksChanged();
    }

    private void OverflowBookmarksFlyout_OnOpening(object sender, object e)
    {
        OverflowBookmarksFlyout.Items.Clear();
        foreach (var bookmark in SidebarBookmarks().Skip(Math.Max(0, _visiblePinnedCount)))
            OverflowBookmarksFlyout.Items.Add(CreateBookmarkMenuItem(bookmark));
        OverflowBookmarksFlyout.Items.Add(new MenuFlyoutSeparator());
        var manager = new MenuFlyoutItem { Text = LocalizationService.Translate("管理书签…", AppServices.Settings.Current.Language) };
        manager.Click += (_, _) => OpenBookmarkManager();
        OverflowBookmarksFlyout.Items.Add(manager);
    }

    private void BookmarkSection_OnDragOver(object sender, DragEventArgs e)
    {
        if (!AppServices.Settings.Current.BookmarkDragReorderEnabled) return;
        if (e.DataView.Contains(StandardDataFormats.Text)) e.AcceptedOperation = DataPackageOperation.Move;
        e.DragUIOverride.IsCaptionVisible = e.DragUIOverride.IsGlyphVisible = false;
    }

    private async void BookmarkSection_OnDrop(object sender, DragEventArgs e)
    {
        if (!AppServices.Settings.Current.BookmarkDragReorderEnabled || !e.DataView.Contains(StandardDataFormats.Text)) return;
        var deferral = e.GetDeferral();
        e.Handled = true;
        try
        {
            var id = await e.DataView.GetTextAsync();
            var bookmark = AppServices.Settings.Current.Bookmarks.FirstOrDefault(x => x.Id == id);
            if (bookmark is null) return;
            var visible = SidebarBookmarks().Take(_visiblePinnedCount).Where(x => x != bookmark).ToArray();
            var before = e.GetPosition(PinnedBookmarksPanel).Y < 0;
            var anchor = before ? visible.FirstOrDefault() : visible.LastOrDefault();
            bookmark.ShowInSidebar = true;
            AppServices.Settings.Current.Bookmarks.Remove(bookmark);
            var destination = anchor is null ? AppServices.Settings.Current.Bookmarks.Count :
                AppServices.Settings.Current.Bookmarks.IndexOf(anchor) + (before ? 0 : 1);
            AppServices.Settings.Current.Bookmarks.Insert(Math.Max(0, destination), bookmark);
            await AppServices.Settings.SaveAsync();
            RefreshPinnedBookmarks();
        }
        finally { deferral.Complete(); }
    }

    private void ShowBookmarkContextMenu(FrameworkElement button, Bookmark bookmark, RightTappedRoutedEventArgs args,
        FlyoutPlacementMode? placement = null)
    {
        var menu = CreateBookmarkContextMenu(bookmark, placement);
        if (placement == FloatingBookmarkFlyoutPlacement || AppServices.Settings.Current.BookmarkBarMode == BookmarkBarMode.Floating)
            _floatingBookmarks?.HoldExpandedForMenu(menu);
        menu.ShowAt(button);
        args.Handled = true;
    }

    private MenuFlyout CreateBookmarkContextMenu(Bookmark bookmark, FlyoutPlacementMode? placement = null)
    {
        var menu = new MenuFlyout { Placement = placement ?? SidebarFlyoutPlacement };
        var edit = new MenuFlyoutItem { Text = LocalizationService.Translate("编辑书签", AppServices.Settings.Current.Language) };
        edit.Click += (_, _) => OpenBookmarkManager(bookmark);
        menu.Items.Add(edit);
        if (!bookmark.IsFolder)
        {
            var replace = new MenuFlyoutItem
            {
                Text = LocalizationService.Translate("以当前网址替换书签地址", AppServices.Settings.Current.Language),
                IsEnabled = ActiveBrowser.CurrentUri is { IsAbsoluteUri: true }
            };
            replace.Click += async (_, _) => await ReplaceBookmarkAddressAsync(bookmark);
            menu.Items.Add(replace);
        }
        var hide = new MenuFlyoutItem { Text = LocalizationService.Translate("从侧边栏隐藏", AppServices.Settings.Current.Language) };
        hide.Click += async (_, _) =>
        {
            bookmark.ShowInSidebar = false;
            await AppServices.Settings.SaveAsync();
            RefreshPinnedBookmarks();
            _bookmarkManagerWindow?.RefreshBookmarks();
        };
        menu.Items.Add(hide);
        menu.Items.Add(new MenuFlyoutSeparator());
        var delete = new MenuFlyoutItem { Text = LocalizationService.Translate("删除书签", AppServices.Settings.Current.Language) };
        delete.Click += async (_, _) => await ConfirmDeleteBookmarkAsync(bookmark);
        menu.Items.Add(delete);
        LocalizationService.ApplyMenu(menu, AppServices.Settings.Current.Language);
        return menu;
    }

    private async Task ReplaceBookmarkAddressAsync(Bookmark bookmark)
    {
        if (bookmark.IsFolder || ActiveBrowser.CurrentUri is not { IsAbsoluteUri: true } uri ||
            !AppServices.Settings.Current.Bookmarks.Contains(bookmark)) return;
        var previous = bookmark.Url;
        bookmark.Url = uri.AbsoluteUri;
        try { await AppServices.Settings.SaveBookmarksAsync(); }
        catch (Exception ex)
        {
            bookmark.Url = previous;
            AppServices.Log($"Could not replace bookmark address: {ex}");
            var dialog = new ContentDialog
            {
                XamlRoot = RootGrid.XamlRoot, RequestedTheme = RootGrid.ActualTheme,
                Title = "保存失败：", Content = ex.Message, CloseButtonText = "关闭"
            };
            LocalizationService.Apply(dialog, AppServices.Settings.Current.Language);
            await ShowBrowserDialogAsync(dialog);
            return;
        }
        FloatingBookmarksChanged();
    }

    private async Task ConfirmDeleteBookmarkAsync(Bookmark bookmark)
    {
        var dialog = new ContentDialog
        {
            XamlRoot = RootGrid.XamlRoot,
            Title = bookmark.IsFolder ? "删除文件夹？" : "删除书签？",
            Content = bookmark.IsFolder ? $"将删除“{bookmark.Title}”及其所有子文件夹和书签，此操作不可撤销。" : $"将删除“{bookmark.Title}”，此操作不可撤销。",
            PrimaryButtonText = "确认删除",
            CloseButtonText = "取消",
            DefaultButton = ContentDialogButton.Close
        };
        LocalizationService.Apply(dialog, AppServices.Settings.Current.Language);
        if (await ShowBrowserDialogAsync(dialog) != ContentDialogResult.Primary) return;
        var removeIds = new HashSet<string> { bookmark.Id };
        var previousCount = -1;
        while (previousCount != removeIds.Count)
        {
            previousCount = removeIds.Count;
            foreach (var entry in AppServices.Settings.Current.Bookmarks)
                if (entry.ParentId is { } parentId && removeIds.Contains(parentId)) removeIds.Add(entry.Id);
        }
        AppServices.Settings.Current.Bookmarks.RemoveAll(x => removeIds.Contains(x.Id));
        await AppServices.Settings.SaveAsync();
        RefreshPinnedBookmarks();
        _bookmarkManagerWindow?.RefreshBookmarks();
    }

    private void OpenBookmarkManager(Bookmark? draft = null)
    {
        if (_bookmarkManagerWindow is not null)
        {
            if (draft is not null) _bookmarkManagerWindow.SelectBookmark(draft);
            _bookmarkManagerWindow.Activate();
            return;
        }
        _bookmarkManagerWindow = new BookmarkManagerWindow(AppServices.Settings.Current, AppWindow, draft);
        _bookmarkManagerWindow.SetAlwaysOnTop(AppServices.Settings.Current.WindowAlwaysOnTop);
        _bookmarkManagerWindow.Changed += async () =>
        {
            await AppServices.Settings.SaveAsync();
            RefreshPinnedBookmarks();
        };
        _bookmarkManagerWindow.Closed += (_, _) => _bookmarkManagerWindow = null;
        _bookmarkManagerWindow.Activate();
    }

    private void BookmarksFlyout_OnOpening(object sender, object e)
    {
        BookmarksFlyout.Items.Clear();
        PopulateBookmarkMenu(BookmarksFlyout.Items, null);
        BookmarksFlyout.Items.Add(new MenuFlyoutSeparator());
        var manager = new MenuFlyoutItem { Text = LocalizationService.Translate("管理书签…", AppServices.Settings.Current.Language) };
        manager.Click += (_, _) => OpenBookmarkManager();
        BookmarksFlyout.Items.Add(manager);
    }

    private async void AddBookmarkButton_OnClick(object sender, RoutedEventArgs e)
    {
        var uri = ActiveBrowser.CurrentUri;
        if (uri is null) return;

        OpenBookmarkManager(new Bookmark { Title = uri.Host, Url = uri.AbsoluteUri, ShowInSidebar = true });
    }

    private void OnExtensionsChanged() => DispatcherQueue.TryEnqueue(async () =>
    {
        RefreshExtensionButtons();
        await RefreshExtensionControllersAsync();
    });

    private void RefreshExtensionButtons()
    {
        RebuildToolButtons();
        RefreshPinnedBookmarks();
    }

    private void RefreshFunctionButtons() => LayoutToolButtons();

    private async Task OpenExtensionActionAsync(BrowserExtensionEntry entry)
    {
        try
        {
            AppServices.Debug($"Extension toolbar action: {entry.Name}; loaded={entry.IsLoaded}.");
            if (!ExtensionService.IsEffective(entry)) throw new InvalidOperationException("插件已停用或尚未加载。");
            if (HasTarouPanel(entry))
                await OpenExtensionPageAsync(entry, "src/views/sidePanel/main.html", compact: true, reuse: true);
            else
            {
                var target = await SetExtensionTargetAsync(entry);
                if (target.ValueKind == System.Text.Json.JsonValueKind.Object)
                    _captureBroker?.Grant(entry, target.GetProperty("id").GetInt32());
                var popup = await GetExtensionPopupAsync(entry);
                AppServices.Debug($"Extension action popup resolved: {entry.Name}; hasPopup={!string.IsNullOrWhiteSpace(popup)}.");
                if (!string.IsNullOrWhiteSpace(popup)) await OpenExtensionPageAsync(entry, popup, compact: true);
                else
                {
                    var options = target.ValueKind == System.Text.Json.JsonValueKind.Object
                        ? System.Text.Json.JsonSerializer.SerializeToElement(new { tabId = target.GetProperty("id").GetInt32() })
                        : System.Text.Json.JsonSerializer.SerializeToElement(new { });
                    var panel = await GetExtensionSidePanelAsync(entry, options, actionClick: true);
                    if (!string.IsNullOrWhiteSpace(panel)) await OpenExtensionSidePanelAsync(entry, panel);
                    else await TriggerExtensionActionAsync(entry);
                }
            }
        }
        catch (Exception ex)
        {
            StatusText.Text = $"插件窗口打开失败：{ex.Message}";
            AppServices.Log($"Could not open extension page: {ex}");
        }
    }

    private static bool HasTarouPanel(BrowserExtensionEntry entry) =>
        entry.Name.Equals("Tarou", StringComparison.OrdinalIgnoreCase) &&
        File.Exists(Path.Combine(entry.FolderPath, "src", "views", "sidePanel", "main.html"));

    private async Task OpenExtensionPageAsync(BrowserExtensionEntry entry, string relativePage, bool compact, bool reuse = false)
    {
        var page = GetExtensionPageUri(entry, relativePage);
        PointInt32? popupPosition = null;
        if (compact && !HasTarouPanel(entry))
        {
            await SetExtensionTargetAsync(entry);
            var button = _toolButtons.TryGetValue("extension:" + entry.Id, out var tool) && tool.Visibility == Visibility.Visible ? tool : MoreButton;
            var point = button.TransformToVisual(RootGrid).TransformPoint(new Windows.Foundation.Point(
                AppServices.Settings.Current.SidebarOnLeft ? button.ActualWidth : 0, button.ActualHeight));
            var scale = WindowInterop.GetDpiScale(_hwnd);
            popupPosition = new PointInt32(AppWindow.Position.X + (int)(point.X * scale), AppWindow.Position.Y + (int)(point.Y * scale));
        }
        await BrowserPopupService.OpenUrlAsync(page.AbsoluteUri, $"Grancypher · {entry.Name}", compact, reuse,
            anchor: reuse || compact ? AppWindow : null,
            dockMode: reuse ? AppServices.Settings.Current.TarouDockMode : TarouDockMode.None,
            anchorHwnd: reuse ? _hwnd : default,
            tarouPanel: reuse && HasTarouPanel(entry), extensionPopup: compact && !HasTarouPanel(entry), popupPosition: popupPosition);
    }

    private static Uri GetExtensionPageUri(BrowserExtensionEntry entry, string relativePage)
    {
        if (string.IsNullOrWhiteSpace(entry.ExtensionId))
            throw new InvalidOperationException("插件尚未加载完成，请稍后再试。");
        var root = new Uri($"chrome-extension://{entry.ExtensionId}/");
        var page = new Uri(root, relativePage);
        if (page.Scheme != root.Scheme || page.Host != root.Host)
            throw new InvalidOperationException("插件页面地址无效。");
        return page;
    }

    private async Task SetTarouDockModeAsync(BrowserExtensionEntry entry, TarouDockMode mode)
    {
        var settings = AppServices.Settings.Current;
        var previous = settings.TarouDockMode;
        settings.TarouDockMode = mode;
        try
        {
            await AppServices.Settings.SaveAsync();
            var url = GetExtensionPageUri(entry, "src/views/sidePanel/main.html").AbsoluteUri;
            BrowserPopupService.UpdateReusableWindowDock(url, AppWindow, mode, _hwnd);
        }
        catch (Exception ex)
        {
            settings.TarouDockMode = previous;
            StatusText.Text = $"太郎吸附设置失败：{ex.Message}";
        }
    }

    private void ShowExtensionMenu(Button button, BrowserExtensionEntry entry, RightTappedRoutedEventArgs args)
    {
        var menu = new MenuFlyout { Placement = SidebarFlyoutPlacement };
        if (HasTarouPanel(entry))
        {
            var panel = new MenuFlyoutItem { Text = "打开太郎侧边栏" };
            panel.Click += async (_, _) => await OpenExtensionActionAsync(entry);
            menu.Items.Add(panel);
            menu.Items.Add(new MenuFlyoutSeparator());
            var mode = AppServices.Settings.Current.TarouDockMode;
            foreach (var (choice, title) in new[]
            {
                (TarouDockMode.None, "不吸附"),
                (TarouDockMode.Left, "吸附到左侧"),
                (TarouDockMode.Right, "吸附到右侧")
            })
            {
                var option = new ToggleMenuFlyoutItem { Text = title, IsChecked = mode == choice };
                option.Click += async (_, _) => await SetTarouDockModeAsync(entry, choice);
                menu.Items.Add(option);
            }
            menu.Items.Add(new MenuFlyoutSeparator());
        }
        if (!string.IsNullOrWhiteSpace(entry.OptionsPage))
        {
            var options = new MenuFlyoutItem { Text = "打开插件选项" };
            options.Click += async (_, _) =>
            {
                try { await OpenExtensionPageAsync(entry, entry.OptionsPage, compact: false); }
                catch (Exception ex) { StatusText.Text = $"插件选项打开失败：{ex.Message}"; }
            };
            menu.Items.Add(options);
        }
        var openFolder = new MenuFlyoutItem { Text = "打开插件文件夹" };
        openFolder.Click += (_, _) =>
        {
            try { Process.Start(new ProcessStartInfo { FileName = entry.FolderPath, UseShellExecute = true }); }
            catch (Exception ex) { StatusText.Text = $"无法打开插件文件夹：{ex.Message}"; }
        };
        menu.Items.Add(openFolder);
        var pin = new ToggleMenuFlyoutItem { Text = "固定到工具区", IsChecked = entry.PinnedToToolbar };
        pin.Click += async (_, _) =>
        {
            entry.PinnedToToolbar = pin.IsChecked;
            await AppServices.Settings.SaveAsync();
            RefreshExtensionButtons();
        };
        menu.Items.Add(pin);
        var manage = new MenuFlyoutItem { Text = "管理插件…" };
        manage.Click += (_, _) => OpenExtensionSettings();
        menu.Items.Add(manage);
        LocalizationService.ApplyMenu(menu, AppServices.Settings.Current.Language);
        menu.ShowAt(button);
        args.Handled = true;
    }

    private void OpenExtensionSettings()
    {
        SettingsButton_OnClick(this, new RoutedEventArgs());
        _settingsWindow?.ShowExperimentalFeatures();
    }

    private void SettingsButton_OnClick(object sender, RoutedEventArgs e)
    {
        if (_settingsWindow is not null)
        {
            _settingsWindow.Activate();
            return;
        }

        _settingsWindow = new SettingsWindow(
            AppServices.Settings.Current,
            AppWindow,
            async kinds =>
            {
                var profile = ActiveBrowser.Profile ?? PrimaryBrowser.Profile ?? SecondaryBrowser.Profile;
                if (profile is null) throw new InvalidOperationException("浏览器尚未初始化。");
                if (kinds is null) await profile.ClearBrowsingDataAsync();
                else await profile.ClearBrowsingDataAsync(kinds.Value);
                if (kinds is null || kinds.Value.HasFlag(CoreWebView2BrowsingDataKinds.DiskCache))
                    await AppServices.ResourceCache.ClearAsync();
            },
            () => ActiveBrowser.ReloadIgnoringCacheAsync(),
            () => ActiveBrowser.Profile ?? PrimaryBrowser.Profile ?? SecondaryBrowser.Profile);
        _settingsWindow.SetAlwaysOnTop(AppServices.Settings.Current.WindowAlwaysOnTop);
        _settingsWindow.SettingsSaved += async restartRequired =>
        {
            await AppServices.Settings.SaveAsync();
            AppServices.BrowserAudio.SetMuted(AppServices.Settings.Current.MuteGameWindows);
            var extensionFailure = false;
            try { await AppServices.Extensions.ApplyExperimentalStateAsync(ActiveBrowser.Profile ?? PrimaryBrowser.Profile); }
            catch (Exception ex) { extensionFailure = true; AppServices.Log($"Some extensions could not apply settings: {ex}"); }
            RefreshExtensionButtons();
            await PrimaryBrowser.RefreshUserScriptsAsync();
            await SecondaryBrowser.RefreshUserScriptsAsync();
            if (PrimaryBrowser.CoreWebView is { } primary) await TarouNotificationAudio.RegisterAsync(primary);
            if (SecondaryBrowser.CoreWebView is { } secondary) await TarouNotificationAudio.RegisterAsync(secondary);
            await PrimaryBrowser.RefreshShortcutsAsync();
            await SecondaryBrowser.RefreshShortcutsAsync();
            await PrimaryBrowser.RefreshInteractionSettingsAsync();
            await SecondaryBrowser.RefreshInteractionSettingsAsync();
            RegisterBossKeys();
            WindowInterop.SetOpacity(_hwnd, AppServices.Settings.Current.WindowOpacity);
            ApplyAppearance();
            if (AppServices.Settings.Current.AutoCropGameContentOnPageLoad)
                FitWindowToGameContent(this, new GameSizeChangedEventArgs(alwaysFit: false));
            UpdateBookmarkBar();
            _bookmarkManagerWindow?.RefreshAppearance();
            _profileManagerWindow?.RefreshAppearance();
            RefreshPinnedBookmarks();
            StatusText.Text = restartRequired
                ? "设置已应用；部分更改将在重启程序后生效。"
                : "设置已保存";
            if (extensionFailure) StatusText.Text += "；" + LocalizationService.Translate("部分插件未能加载，请在实验性功能中查看详情。", AppServices.Settings.Current.Language);
        };
        _settingsWindow.WelcomeRequested += OpenWelcomeWizard;
        _settingsWindow.Closed += (_, _) => _settingsWindow = null;
        _settingsWindow.Activate();
    }

    private void OpenWelcomeWizard()
    {
        if (_welcomeWindow is not null)
        {
            _welcomeWindow.Activate();
            return;
        }
        _welcomeWindow = new WelcomeWindow(reopenedFromSettings: true);
        _welcomeWindow.SetAlwaysOnTop(AppServices.Settings.Current.WindowAlwaysOnTop);
        _welcomeWindow.Completed += () =>
        {
            StatusText.Text = "向导设置已保存；数据目录或缓存更改将在重启应用后生效";
            ApplyAppearance();
            return Task.CompletedTask;
        };
        _welcomeWindow.Closed += (_, _) => _welcomeWindow = null;
        _welcomeWindow.Activate();
    }

    private void AboutButton_OnClick(object sender, RoutedEventArgs e)
    {
        if (_aboutWindow is not null)
        {
            _aboutWindow.Activate();
            return;
        }

        _aboutWindow = new AboutWindow(AppWindow);
        if (_availableRelease is not null) _aboutWindow.ShowRelease(_availableRelease);
        _aboutWindow.SetAlwaysOnTop(AppServices.Settings.Current.WindowAlwaysOnTop);
        _aboutWindow.Closed += (_, _) => _aboutWindow = null;
        _aboutWindow.Activate();
    }
}
