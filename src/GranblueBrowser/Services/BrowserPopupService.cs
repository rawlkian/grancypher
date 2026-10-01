using GranblueBrowser.Interop;
using GranblueBrowser.Models;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Microsoft.Web.WebView2.Core;
using Windows.Graphics;
using Windows.UI;
using WinRT.Interop;

namespace GranblueBrowser.Services;

internal static class BrowserPopupService
{
    // WinUI windows need a managed reference for their entire lifetime.
    private static readonly HashSet<BrowserPopupWindow> OpenWindows = [];
    private static readonly Dictionary<string, BrowserPopupWindow> ReusableWindows = new(StringComparer.Ordinal);
    private static AppWindow? BookmarkDockOwner;
    private static TarouDockMode BookmarkDockSide;
    private static int BookmarkDockWidth;

    public static async Task ForwardTarouWebSocketAsync(string payload)
    {
        var entry = AppServices.Settings.Current.Extensions.FirstOrDefault(x =>
            x.Enabled && x.Name.Equals("Tarou", StringComparison.OrdinalIgnoreCase));
        if (entry is null) return;
        var panel = OpenWindows.FirstOrDefault(x => x.IsTarouPanel &&
            x.WebView is { } core && core.Source.StartsWith($"chrome-extension://{entry.ExtensionId}/", StringComparison.Ordinal));
        if (panel is null) return;
        var message = System.Text.Json.JsonSerializer.Serialize(new
        {
            type = TarouCompatibilityService.MessageType, payloadData = payload
        });
        await panel.WebView.ExecuteScriptAsync($"chrome.runtime.sendMessage({message}).catch(error => console.error('Grancypher Tarou bridge:', error));");
    }

    public static void SetBookmarkDockSpan(AppWindow? owner, TarouDockMode side, int width)
    {
        width = Math.Max(0, width);
        if (BookmarkDockOwner?.Id.Value == owner?.Id.Value &&
            BookmarkDockSide == side && BookmarkDockWidth == width) return;
        BookmarkDockOwner = owner;
        BookmarkDockSide = side;
        BookmarkDockWidth = width;
        foreach (var popup in OpenWindows) popup.RefreshDockPosition();
    }

    public static async Task OpenUrlAsync(string url, string title, bool compact = false, bool reuse = false,
        AppWindow? anchor = null, TarouDockMode dockMode = TarouDockMode.None, nint anchorHwnd = default,
        bool tarouPanel = false)
    {
        if (reuse && ReusableWindows.TryGetValue(url, out var existing))
        {
            existing.SetDock(anchor, dockMode, anchorHwnd);
            existing.SetAlwaysOnTop(AppServices.Settings.Current.WindowAlwaysOnTop &&
                (!existing.IsTarouPanel || AppServices.Settings.Current.TarouFollowAlwaysOnTop));
            existing.Activate();
            return;
        }

        var environment = await AppServices.BrowserEnvironment.GetAsync();
        var popup = new BrowserPopupWindow(title, compact, tarouPanel, tarouPanel ? new Uri(url).AbsolutePath : null);
        popup.SetDock(anchor, dockMode, anchorHwnd);
        OpenWindows.Add(popup);
        if (reuse) ReusableWindows[url] = popup;
        popup.Closed += (_, _) =>
        {
            OpenWindows.Remove(popup);
            if (reuse) ReusableWindows.Remove(url);
        };
        popup.Activate();
        popup.RefreshDockPosition();
        try
        {
            await popup.InitializeAsync(environment);
            popup.WebView.Navigate(url);
        }
        catch
        {
            popup.Close();
            throw;
        }
    }

    public static void UpdateReusableWindowDock(string url, AppWindow owner, TarouDockMode mode, nint ownerHwnd)
    {
        if (ReusableWindows.TryGetValue(url, out var popup)) popup.SetDock(owner, mode, ownerHwnd);
    }

    public static void RefreshAppearance()
    {
        foreach (var popup in OpenWindows) popup.RefreshAppearance();
    }

    public static void SetVisible(bool visible)
    {
        foreach (var popup in OpenWindows)
            WindowInterop.SetVisible(WindowNative.GetWindowHandle(popup), visible);
    }

    public static void SetApplicationAlwaysOnTop(bool mainWindowTopmost, bool tarouFollow)
    {
        foreach (var popup in OpenWindows)
            popup.SetAlwaysOnTop(mainWindowTopmost && (!popup.IsTarouPanel || tarouFollow));
    }

    public static void CloseTarouPanels()
    {
        foreach (var popup in OpenWindows.Where(window => window.IsTarouPanel).ToArray())
            popup.Close();
    }

    public static async void OnNewWindowRequested(CoreWebView2 sender, CoreWebView2NewWindowRequestedEventArgs args)
    {
        var deferral = args.GetDeferral();
        BrowserPopupWindow? popup = null;
        try
        {
            var environment = await AppServices.BrowserEnvironment.GetAsync();
            var tarou = AppServices.Settings.Current.Extensions.FirstOrDefault(entry => entry.Enabled &&
                entry.Name.Equals("Tarou", StringComparison.OrdinalIgnoreCase) &&
                args.Uri.StartsWith($"chrome-extension://{entry.ExtensionId}/", StringComparison.Ordinal));
            popup = new BrowserPopupWindow(tarou is null ? "Grancypher · 弹出窗口" : "Grancypher · Tarou",
                compact: tarou is not null, tarouPanel: tarou is not null,
                sizeKey: tarou is null ? null : new Uri(args.Uri).AbsolutePath);
            OpenWindows.Add(popup);
            popup.Closed += (_, _) => OpenWindows.Remove(popup);
            popup.Activate();

            // Reusing the opener's environment/profile preserves window.opener and cookies.
            await popup.InitializeAsync(environment);
            args.NewWindow = popup.WebView;
        }
        catch (Exception ex)
        {
            popup?.Close();
            AppServices.Log($"Could not open browser popup: {ex}");
        }
        finally { deferral.Complete(); }
    }

    private sealed class BrowserPopupWindow : Window
    {
        private readonly WebView2 _browser = new();
        private readonly Grid _root = new();
        private readonly Grid _titleDragRegion = new();
        private readonly OverlappedPresenter? _presenter;
        private readonly nint _hwnd;
        private uint? _dragPointerId;
        private PointInt32 _dragStartCursor;
        private PointInt32 _dragStartWindow;
        private AppWindow? _dockOwner;
        private nint _dockOwnerHwnd;
        private TarouDockMode _dockMode;
        private bool _positioning;
        private readonly string? _sizeKey;
        private PopupWindowSize? _lastNormalSize;
        public bool IsTarouPanel { get; }

        public BrowserPopupWindow(string title = "Grancypher · 弹出窗口", bool compact = false,
            bool tarouPanel = false, string? sizeKey = null)
        {
            IsTarouPanel = tarouPanel;
            _sizeKey = sizeKey;
            Title = title;
            _hwnd = WindowNative.GetWindowHandle(this);
            WindowInterop.SetOpacity(_hwnd, AppServices.Settings.Current.WindowOpacity);
            AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "GranblueLogo.ico"));
            _presenter = AppWindow.Presenter as OverlappedPresenter;
            _presenter?.SetBorderAndTitleBar(hasBorder: true, hasTitleBar: false);
            SetAlwaysOnTop(AppServices.Settings.Current.WindowAlwaysOnTop &&
                (!tarouPanel || AppServices.Settings.Current.TarouFollowAlwaysOnTop));
            var scale = AppServices.Settings.Current.HighDpiOptimizationEnabled
                ? WindowInterop.GetDpiScale(_hwnd) : 1;
            var workArea = DisplayArea.GetFromWindowId(AppWindow.Id, DisplayAreaFallback.Primary).WorkArea;
            var desiredWidth = compact ? 440 : 820;
            var desiredHeight = compact ? 600 : 740;
            if (sizeKey is not null && AppServices.Settings.Current.TarouWindowSizes.TryGetValue(sizeKey, out var saved) && saved is not null)
            {
                desiredWidth = Math.Clamp(saved.Width, 200, 4096);
                desiredHeight = Math.Clamp(saved.Height, 200, 4096);
            }
            _lastNormalSize = new PopupWindowSize { Width = desiredWidth, Height = desiredHeight };
            AppWindow.Resize(new SizeInt32(
                Math.Min((int)Math.Ceiling(desiredWidth * scale), Math.Max(1, workArea.Width - 24)),
                Math.Min((int)Math.Ceiling(desiredHeight * scale), Math.Max(1, workArea.Height - 24))));

            _root.RowDefinitions.Add(new RowDefinition { Height = new GridLength(26) });
            _root.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
            var titleBar = new Grid
            {
                Background = Brush("TitleBarBrush"), BorderBrush = Brush("HairlineBrush"),
                BorderThickness = new Thickness(0, 0, 0, 1)
            };
            _titleDragRegion.Background = new SolidColorBrush(Color.FromArgb(0, 0, 0, 0));
            _titleDragRegion.PointerPressed += TitleDragRegion_OnPointerPressed;
            _titleDragRegion.PointerMoved += TitleDragRegion_OnPointerMoved;
            _titleDragRegion.PointerReleased += (_, e) => StopDragging(e.Pointer);
            _titleDragRegion.PointerCanceled += (_, e) => StopDragging(e.Pointer);
            _titleDragRegion.PointerCaptureLost += (_, _) => _dragPointerId = null;
            _titleDragRegion.Children.Add(new Image
            {
                Source = new BitmapImage(new Uri(Path.Combine(AppContext.BaseDirectory, "Assets", "GranblueLogoTransparent.png"))),
                Width = 38, Height = 18, HorizontalAlignment = HorizontalAlignment.Left,
                VerticalAlignment = VerticalAlignment.Center, Stretch = Stretch.Uniform
            });
            _titleDragRegion.Children.Add(new TextBlock
            {
                Text = title, FontSize = 10, FontWeight = Microsoft.UI.Text.FontWeights.SemiBold,
                Foreground = Brush("PrimaryTextBrush"), TextTrimming = TextTrimming.CharacterEllipsis,
                HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center,
                Margin = new Thickness(74, 0, 74, 0)
            });
            titleBar.Children.Add(_titleDragRegion);

            var controls = new StackPanel
            {
                Orientation = Orientation.Horizontal, Spacing = 3,
                HorizontalAlignment = HorizontalAlignment.Right, VerticalAlignment = VerticalAlignment.Center,
                Margin = new Thickness(0, 0, 5, 0)
            };
            controls.Children.Add(ControlButton("\uE921", "最小化", "WindowControlBrush", () => _presenter?.Minimize()));
            controls.Children.Add(ControlButton("\uE740", "最大化 / 还原", "WindowControlAltBrush", ToggleMaximize));
            controls.Children.Add(ControlButton("\uE8BB", "关闭", "WindowControlCloseBrush", Close));
            titleBar.Children.Add(controls);
            _root.Children.Add(titleBar);
            Grid.SetRow(_browser, 1);
            _root.Children.Add(_browser);
            Content = new Border
            {
                Background = Brush("AppSurfaceBrush"), BorderBrush = Brush("HairlineBrush"),
                BorderThickness = new Thickness(1), Child = _root
            };
            RefreshAppearance();
            AppWindow.Changed += (_, args) =>
            {
                if (!args.DidSizeChange || _sizeKey is null || _presenter?.State != OverlappedPresenterState.Restored) return;
                var dpi = AppServices.Settings.Current.HighDpiOptimizationEnabled ? WindowInterop.GetDpiScale(_hwnd) : 1;
                _lastNormalSize!.Width = Math.Clamp((int)Math.Round(AppWindow.Size.Width / dpi), 200, 4096);
                _lastNormalSize.Height = Math.Clamp((int)Math.Round(AppWindow.Size.Height / dpi), 200, 4096);
            };
            Closed += (_, _) =>
            {
                if (_sizeKey is not null && _lastNormalSize is not null)
                {
                    AppServices.Settings.Current.TarouWindowSizes[_sizeKey] = _lastNormalSize;
                    try { AppServices.Settings.Save(); }
                    catch (Exception ex) { AppServices.Log($"Could not save Tarou window size: {ex.Message}"); }
                }
                SetDock(null, TarouDockMode.None);
            };
        }

        public CoreWebView2 WebView => _browser.CoreWebView2;

        public void SetAlwaysOnTop(bool enabled)
        {
            if (_presenter is not null) _presenter.IsAlwaysOnTop = enabled;
        }

        public void RefreshAppearance()
        {
            var settings = AppServices.Settings.Current;
            WindowInterop.SetOpacity(_hwnd, settings.WindowOpacity);
            AppearanceService.Apply(settings, _root);
            AppearanceService.ApplyBackdrop(this, settings);
            if (_browser.CoreWebView2 is { } webView)
                webView.Profile.PreferredColorScheme = AppearanceService.ResolveTheme(settings) == ElementTheme.Dark
                    ? CoreWebView2PreferredColorScheme.Dark : CoreWebView2PreferredColorScheme.Light;
        }

        public void SetDock(AppWindow? owner, TarouDockMode mode, nint ownerHwnd = default)
        {
            if (_dockOwner is not null) _dockOwner.Changed -= DockOwner_OnChanged;
            _dockMode = mode;
            _dockOwner = mode == TarouDockMode.None ? null : owner;
            _dockOwnerHwnd = _dockOwner is null ? default : ownerHwnd;
            // A docked popup is owned by the game window so it follows its Z order
            // during dragging, without becoming globally always-on-top.
            WindowInterop.SetOwner(_hwnd, _dockOwnerHwnd);
            if (_dockOwner is not null)
            {
                _dockOwner.Changed += DockOwner_OnChanged;
                PositionBesideOwner();
            }
        }

        private void DockOwner_OnChanged(AppWindow sender, AppWindowChangedEventArgs args)
        {
            if (args.DidPositionChange || args.DidSizeChange) PositionBesideOwner();
        }

        public void RefreshDockPosition() => PositionBesideOwner();

        private void PositionBesideOwner()
        {
            if (_dockOwner is null || _positioning) return;
            _positioning = true;
            try
            {
                var owner = _dockOwner;
                var work = DisplayArea.GetFromWindowId(owner.Id, DisplayAreaFallback.Nearest).WorkArea;
                var width = AppWindow.Size.Width;
                var height = AppWindow.Size.Height;
                var ownerLeft = owner.Position.X;
                var ownerRight = ownerLeft + owner.Size.Width;
                if (_dockOwnerHwnd != default && WindowInterop.TryGetVisibleBounds(_dockOwnerHwnd, out var ownerVisible))
                {
                    ownerLeft = ownerVisible.X;
                    ownerRight = ownerVisible.X + ownerVisible.Width;
                }
                var popupLeftInset = 0;
                var popupRightInset = width;
                if (WindowInterop.TryGetVisibleBounds(_hwnd, out var popupVisible))
                {
                    popupLeftInset = popupVisible.X - AppWindow.Position.X;
                    popupRightInset = popupVisible.X + popupVisible.Width - AppWindow.Position.X;
                }
                const int snugOverlap = 3;
                int Candidate(TarouDockMode side)
                {
                    var bookmarkSpan = BookmarkDockOwner is not null &&
                        owner.Id.Value == BookmarkDockOwner.Id.Value && side == BookmarkDockSide
                        ? BookmarkDockWidth : 0;
                    return side == TarouDockMode.Left
                        ? ownerLeft - bookmarkSpan - popupRightInset + snugOverlap
                        : ownerRight + bookmarkSpan - popupLeftInset - snugOverlap;
                }
                bool Fits(int candidate) => candidate >= work.X &&
                    candidate + width <= work.X + work.Width;
                int VisibleWidth(int candidate) => Math.Max(0,
                    Math.Min(candidate + width, work.X + work.Width) - Math.Max(candidate, work.X));
                var preferredX = Candidate(_dockMode);
                var alternateSide = _dockMode == TarouDockMode.Left
                    ? TarouDockMode.Right : TarouDockMode.Left;
                var alternateX = Candidate(alternateSide);
                var desiredX = Fits(preferredX) || !Fits(alternateX) &&
                    VisibleWidth(preferredX) >= VisibleWidth(alternateX)
                    ? preferredX : alternateX;
                var x = Math.Clamp(desiredX, work.X, Math.Max(work.X, work.X + work.Width - width));
                var y = Math.Clamp(owner.Position.Y, work.Y, Math.Max(work.Y, work.Y + work.Height - height));
                AppWindow.Move(new PointInt32(x, y));
            }
            finally { _positioning = false; }
        }

        private static SolidColorBrush Brush(string key) => (SolidColorBrush)Application.Current.Resources[key];

        private static Button ControlButton(string glyph, string tooltip, string brushKey, Action action)
        {
            var button = new Button
            {
                Style = (Style)Application.Current.Resources["WindowControlButtonStyle"],
                Background = Brush(brushKey), Content = new FontIcon { Glyph = glyph, FontSize = 9 }
            };
            ToolTipService.SetToolTip(button, tooltip);
            button.Click += (_, _) => action();
            return button;
        }

        private void ToggleMaximize()
        {
            if (_presenter?.State == OverlappedPresenterState.Maximized) _presenter.Restore();
            else _presenter?.Maximize();
        }

        private void TitleDragRegion_OnPointerPressed(object sender, PointerRoutedEventArgs e)
        {
            if (_presenter?.State != OverlappedPresenterState.Restored ||
                !e.GetCurrentPoint(_titleDragRegion).Properties.IsLeftButtonPressed ||
                !WindowInterop.TryGetCursorPosition(out var cursor) ||
                !_titleDragRegion.CapturePointer(e.Pointer)) return;
            _dragPointerId = e.Pointer.PointerId;
            _dragStartCursor = cursor;
            _dragStartWindow = AppWindow.Position;
            e.Handled = true;
        }

        private void TitleDragRegion_OnPointerMoved(object sender, PointerRoutedEventArgs e)
        {
            if (_dragPointerId != e.Pointer.PointerId) return;
            if (!e.GetCurrentPoint(_titleDragRegion).Properties.IsLeftButtonPressed)
            {
                StopDragging(e.Pointer);
                return;
            }
            if (!WindowInterop.TryGetCursorPosition(out var cursor)) return;
            AppWindow.Move(new PointInt32(
                _dragStartWindow.X + cursor.X - _dragStartCursor.X,
                _dragStartWindow.Y + cursor.Y - _dragStartCursor.Y));
            e.Handled = true;
        }

        private void StopDragging(Pointer pointer)
        {
            if (_dragPointerId != pointer.PointerId) return;
            _dragPointerId = null;
            _titleDragRegion.ReleasePointerCapture(pointer);
        }

        public async Task InitializeAsync(CoreWebView2Environment environment)
        {
            await _browser.EnsureCoreWebView2Async(environment);
            var webView = _browser.CoreWebView2;
            await AppServices.BrowserEnvironment.ConfigureCacheAsync(webView);
            webView.Profile.PreferredColorScheme = AppearanceService.ResolveTheme(AppServices.Settings.Current) == ElementTheme.Dark
                ? CoreWebView2PreferredColorScheme.Dark : CoreWebView2PreferredColorScheme.Light;
            webView.Settings.IsStatusBarEnabled = false;
            var settings = AppServices.Settings.Current;
            webView.Settings.AreDefaultContextMenusEnabled = settings.ContextMenusEnabled;
            webView.ContextMenuRequested += (_, args) => TarouCompatibilityService.RemoveTarouWindowMenus(args.MenuItems);
            await PageCustomizationService.RegisterInteractionSettingsAsync(webView, settings.ElementDraggingEnabled);
            await UserScriptService.RegisterAsync(webView, AppServices.Settings.Current.UserScripts);
            webView.NavigationCompleted += (_, args) =>
            {
                if (!args.IsSuccess) AppServices.Log($"Popup navigation failed: {args.WebErrorStatus}");
            };
            webView.NewWindowRequested += OnNewWindowRequested;
            webView.WindowCloseRequested += (_, _) => Close();
        }
    }
}
