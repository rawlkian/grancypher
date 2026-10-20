using GranblueBrowser.Interop;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Windows.ApplicationModel.DataTransfer;
using Windows.Graphics;
using WinRT.Interop;

namespace GranblueBrowser;

// One themed WinUI panel. Entries are plain rows; only the panel has a border.
internal sealed class FloatingBookmarkWindow : Window
{
    private static double BookmarkScale => AppServices.Settings.Current.BookmarkBarScale;
    private static int Scaled(double size) => (int)Math.Round(size * BookmarkScale);
    private static int MinFullWidth => Scaled(76);
    private static int MaxFullWidth => Scaled(360);
    private static int MinIconWidth => Scaled(44);
    private static int MaxIconWidth => Scaled(120);
    private static int RowHeight => Scaled(28);
    private static int HandleHeight => Scaled(15);
    private readonly MainWindow _owner;
    private readonly nint _hwnd;
    private readonly OverlappedPresenter? _presenter;
    private readonly Grid _frame = new();
    private readonly Border _backgroundCover = new() { Margin = new Thickness(-1), IsHitTestVisible = false };
    private readonly Border _surface = new();
    private readonly Grid _layout = new();
    private readonly StackPanel _rows = new();
    private Border? _handleRow;
    private readonly Border _resizeGrip = new();
    private readonly Grid _resizeHint = new();
    private readonly Border _resizeHintShadow = new();
    private readonly Border _resizeHintLine = new();
    private readonly Microsoft.UI.Dispatching.DispatcherQueueTimer _collapseTimer;
    private string _layoutSignature = string.Empty;
    private int _contentAlignmentMode = -1;
    private WindowFlatEdge _flatEdge;
    private double _edgeScale = -1;
    private (int Width, int Height, int Diameter, WindowFlatEdge Edge)? _windowShape;
    private bool _positioning;
    private bool _closed;
    private bool _hasPositioned;
    private bool _lastDocked;
    private bool _hoverExpanded;
    private int _openBookmarkMenus;
    private uint? _dragPointerId;
    private PointInt32 _dragStartCursor;
    private double _dragStartOffsetX;
    private double _dragStartOffsetY;
    private uint? _resizePointerId;
    private PointInt32 _resizeStartCursor;
    private int _resizeStartWidth;
    private double _resizeStartOffsetX;
    private TarouDockMode _resizeStartSide;

    public FloatingBookmarkWindow(MainWindow owner)
    {
        _owner = owner;
        _collapseTimer = DispatcherQueue.CreateTimer();
        _collapseTimer.Interval = TimeSpan.FromMilliseconds(150);
        _collapseTimer.IsRepeating = false;
        _collapseTimer.Tick += (_, _) =>
        {
            _collapseTimer.Stop();
            if (!IsCursorOverWindow() && _openBookmarkMenus == 0 &&
                !_resizePointerId.HasValue && !_dragPointerId.HasValue)
                SetHoverExpanded(false);
        };
        _lastDocked = AppServices.Settings.Current.BookmarkFloatDocked;
        _hwnd = WindowNative.GetWindowHandle(this);
        WindowInterop.SetOwner(_hwnd, WindowNative.GetWindowHandle(owner));
        Title = LocalizationService.Translate("Grancypher · 书签栏", AppServices.Settings.Current.Language);
        AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "GranblueLogo.ico"));
        _presenter = AppWindow.Presenter as OverlappedPresenter;
        _presenter?.SetBorderAndTitleBar(false, false);
        if (_presenter is not null)
        {
            _presenter.IsResizable = false;
            _presenter.IsMaximizable = false;
        }
        WindowInterop.RemoveFloatingWindowEdge(_hwnd);
        WindowInterop.UseCustomRoundedFrame(_hwnd);
        _surface.BorderThickness = new Thickness(1);
        _surface.CornerRadius = new CornerRadius(8);
        _surface.Padding = new Thickness(0);
        _surface.HorizontalAlignment = HorizontalAlignment.Stretch;
        _surface.VerticalAlignment = VerticalAlignment.Stretch;
        _layout.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        _layout.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(10) });
        _layout.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        _layout.RowDefinitions.Add(new RowDefinition { Height = new GridLength(0) });
        _layout.Children.Add(_rows);
        _resizeGrip.Width = 10;
        _resizeGrip.Background = TransparentBrush();
        _resizeHint.Width = 8;
        _resizeHint.Height = 28;
        _resizeHint.Opacity = 0.72;
        _resizeHint.HorizontalAlignment = HorizontalAlignment.Center;
        _resizeHint.VerticalAlignment = VerticalAlignment.Center;
        _resizeHintShadow.Width = 7;
        _resizeHintShadow.Height = 26;
        _resizeHintShadow.CornerRadius = new CornerRadius(3);
        _resizeHintShadow.HorizontalAlignment = HorizontalAlignment.Center;
        _resizeHintShadow.VerticalAlignment = VerticalAlignment.Center;
        _resizeHintLine.Width = 2;
        _resizeHintLine.Height = 20;
        _resizeHintLine.CornerRadius = new CornerRadius(1);
        _resizeHintLine.HorizontalAlignment = HorizontalAlignment.Center;
        _resizeHintLine.VerticalAlignment = VerticalAlignment.Center;
        _resizeHint.Children.Add(_resizeHintShadow);
        _resizeHint.Children.Add(_resizeHintLine);
        _resizeGrip.Child = _resizeHint;
        _resizeGrip.PointerEntered += (_, _) =>
        {
            SetHoverExpanded(true);
            _resizeHint.Opacity = 1;
            WindowInterop.ShowHorizontalResizeCursor();
        };
        _resizeGrip.PointerExited += (_, _) => _resizeHint.Opacity = 0.72;
        _resizeGrip.PointerPressed += ResizeGrip_OnPointerPressed;
        _resizeGrip.PointerMoved += ResizeGrip_OnPointerMoved;
        _resizeGrip.PointerReleased += (_, args) => StopResizing(args.Pointer);
        _resizeGrip.PointerCanceled += (_, args) => StopResizing(args.Pointer);
        _resizeGrip.PointerCaptureLost += (_, _) => _resizePointerId = null;
        ToolTipService.SetToolTip(_resizeGrip, LocalizationService.Translate(
            "调整书签栏宽度", AppServices.Settings.Current.Language));
        _layout.Children.Add(_resizeGrip);
        Grid.SetColumn(_resizeGrip, 1);
        _surface.Child = _layout;
        _surface.AllowDrop = true;
        _surface.PointerEntered += (_, _) =>
        {
            _collapseTimer.Stop();
            SetHoverExpanded(true);
        };
        _surface.PointerExited += (_, _) =>
        {
            if (!_resizePointerId.HasValue && !_dragPointerId.HasValue && _openBookmarkMenus == 0)
                ScheduleCollapse();
        };
        _surface.DragOver += OnDragOver;
        _surface.Drop += OnDrop;
        // Paint beyond the native clip, rather than rounding the fill a second
        // time in XAML. Different rasterizers otherwise expose the HWND backdrop
        // between the two curves, especially at fractional display scaling.
        _frame.Children.Add(_backgroundCover);
        _frame.Children.Add(_surface);
        Content = _frame;
        _surface.Loaded += (_, _) => UpdateWindowShape();
        _surface.SizeChanged += (_, _) => UpdateWindowShape();
        owner.AppWindow.Changed += Owner_OnChanged;
        Closed += (_, _) =>
        {
            _closed = true;
            _collapseTimer.Stop();
            owner.AppWindow.Changed -= Owner_OnChanged;
            BrowserPopupService.SetBookmarkDockSpan(null, TarouDockMode.None, 0);
        };
        RefreshAppearance();
        RefreshBookmarks();
    }

    public TarouDockMode CurrentDockSide { get; private set; }

    public void SetAlwaysOnTop(bool enabled)
    {
        if (_presenter is not null) _presenter.IsAlwaysOnTop = enabled;
    }

    public void RefreshAppearance()
    {
        var settings = AppServices.Settings.Current;
        _resizeGrip.Width = 10 * BookmarkScale;
        var gripColumn = Grid.GetColumn(_resizeGrip);
        _layout.ColumnDefinitions[gripColumn].Width = new GridLength(10 * BookmarkScale);
        _layout.ColumnDefinitions[1 - gripColumn].Width = new GridLength(1, GridUnitType.Star);
        _resizeHint.Width = 8 * BookmarkScale;
        _resizeHint.Height = 28 * BookmarkScale;
        _resizeHintShadow.Width = 7 * BookmarkScale;
        _resizeHintShadow.Height = 26 * BookmarkScale;
        _resizeHintShadow.CornerRadius = new CornerRadius(3 * BookmarkScale);
        _resizeHintLine.Width = 2 * BookmarkScale;
        _resizeHintLine.Height = 20 * BookmarkScale;
        AppearanceService.Apply(settings, _surface);
        // The panel slider controls only its surface and border; the selected material stays unchanged.
        AppearanceService.ApplyBackdrop(this, settings);
        var opacity = 1 - Math.Clamp(settings.BookmarkFloatSurfaceTransparency, 0, 1);
        var surfaceAlpha = ((SolidColorBrush)Brush("SidebarBrush")).Color.A;
        var borderAlpha = ((SolidColorBrush)Brush("HairlineBrush")).Color.A;
        _backgroundCover.Background = ThemeBrushWithAlpha("SidebarBrush", (byte)Math.Round(surfaceAlpha * opacity));
        _surface.Background = TransparentBrush();
        _surface.BorderBrush = ThemeBrushWithAlpha("HairlineBrush", (byte)Math.Round(borderAlpha * opacity));
        ToolTipService.SetToolTip(_resizeGrip, LocalizationService.Translate(
            "调整书签栏宽度", settings.Language));
        _resizeHintShadow.Background = ThemeBrushWithAlpha("PrimaryTextBrush", 24);
        _resizeHintLine.Background = ThemeBrushWithAlpha("PrimaryTextBrush", 135);
        WindowInterop.SetOpacity(_hwnd, settings.WindowOpacity);
        SetAlwaysOnTop(settings.WindowAlwaysOnTop);
    }

    public void RefreshBookmarks()
    {
        if (_closed) return;
        var settings = AppServices.Settings.Current;
        var pinned = settings.Bookmarks.Where(bookmark => bookmark.ShowInSidebar).ToList();
        var scale = WindowInterop.GetDpiScale(_hwnd);
        var work = DisplayArea.GetFromWindowId(_owner.AppWindow.Id, DisplayAreaFallback.Nearest).WorkArea;
        var maxHeight = Math.Max(58, Math.Min(_owner.AppWindow.Size.Height, work.Height) / scale - 16);
        var maxRows = Math.Max(2, (int)Math.Floor((maxHeight - 2) / RowHeight));
        var showHandle = settings.BookmarkFloatDragHandleEnabled && maxRows >= 3;
        var showAdd = maxRows - (showHandle ? 1 : 0) >= (pinned.Count > 0 ? 3 : 2);
        var fixedRows = 1 + (showAdd ? 1 : 0) + (showHandle ? 1 : 0);
        var available = Math.Max(0, maxRows - fixedRows);
        var visibleCount = pinned.Count <= available ? pinned.Count : Math.Max(0, available - 1);
        if (pinned.Count > 0 && available == 0)
        {
            showHandle = false;
            showAdd = false;
            available = Math.Max(1, maxRows - 1);
            visibleCount = pinned.Count <= available ? pinned.Count : Math.Max(0, available - 1);
        }

        var entries = new List<Entry>();
        if (showHandle && settings.BookmarkFloatDragHandleOnTop)
            entries.Add(new Entry(RowKind.Handle, null, "拖动书签栏", string.Empty, 0));
        entries.Add(new Entry(RowKind.Bookmarks, null, "书签", "\uE734", 0));
        if (showAdd) entries.Add(new Entry(RowKind.Add, null, "收藏", "\uE710", 0));
        foreach (var bookmark in pinned.Take(visibleCount))
            entries.Add(new Entry(RowKind.Bookmark, bookmark, bookmark.Title, string.Empty, 0));
        if (visibleCount < pinned.Count)
            entries.Add(new Entry(RowKind.Overflow, null, "更多书签", "\uE10C", visibleCount));
        if (showHandle && !settings.BookmarkFloatDragHandleOnTop)
            entries.Add(new Entry(RowKind.Handle, null, "拖动书签栏", string.Empty, 0));

        var full = IsFull(settings);
        var signature = $"{settings.Language}|{AppearanceService.ResolveTheme(settings)}|{settings.BookmarkFloatDisplay}|{settings.BookmarkFloatShowIcons}|{settings.BookmarkDragReorderEnabled}|{BookmarkScale}|" +
            string.Join('|', entries.Select(entry =>
                $"{entry.Kind}:{entry.Bookmark?.Id}:{entry.Title}:{entry.Bookmark?.IconSource}:{entry.Bookmark?.IconText}:{entry.Bookmark?.IconColor}:{entry.OverflowSkip}"));
        if (signature != _layoutSignature)
        {
            _rows.Children.Clear();
            if (_handleRow is not null) _layout.Children.Remove(_handleRow);
            _handleRow = null;
            foreach (var entry in entries)
            {
                var row = CreateRow(entry, full);
                if (entry.Kind == RowKind.Handle) _handleRow = row;
                else _rows.Children.Add(row);
            }
            if (_handleRow is not null)
            {
                _handleRow.HorizontalAlignment = HorizontalAlignment.Left;
                Grid.SetColumnSpan(_handleRow, 2);
                _layout.Children.Add(_handleRow);
            }
            _layoutSignature = signature;
            _contentAlignmentMode = -1;
        }
        var handleRow = showHandle && settings.BookmarkFloatDragHandleOnTop ? 0 : 1;
        var bodyRow = handleRow == 0 ? 1 : 0;
        SetRowHeight(_layout.RowDefinitions[handleRow], new GridLength(showHandle ? HandleHeight : 0));
        SetRowHeight(_layout.RowDefinitions[bodyRow], new GridLength(1, GridUnitType.Star));
        if (Grid.GetRow(_rows) != bodyRow) Grid.SetRow(_rows, bodyRow);
        if (Grid.GetRow(_resizeGrip) != bodyRow) Grid.SetRow(_resizeGrip, bodyRow);
        if (_handleRow is not null && Grid.GetRow(_handleRow) != handleRow)
            Grid.SetRow(_handleRow, handleRow);
        var width = CurrentWidth(settings);
        var height = 2 + entries.Sum(entry => entry.Kind == RowKind.Handle ? HandleHeight : RowHeight);
        var size = new SizeInt32((int)Math.Ceiling(width * scale),
            (int)Math.Ceiling(height * scale));
        PositionAndResize(size);
        ApplyRowWidths(width);
    }

    private Border CreateRow(Entry entry, bool full)
    {
        var handle = entry.Kind == RowKind.Handle;
        var handleOnTop = AppServices.Settings.Current.BookmarkFloatDragHandleOnTop;
        var restingBorder = handle
            ? handleOnTop ? new Thickness(0, 0, 0, 1) : new Thickness(0, 1, 0, 0)
            : new Thickness(0);
        var row = new Border
        {
            Height = handle ? HandleHeight : RowHeight,
            CornerRadius = handle ? new CornerRadius(0) : new CornerRadius(4 * BookmarkScale),
            BorderThickness = restingBorder,
            BorderBrush = handle ? Brush("HairlineBrush") : null,
            Padding = !handle ? new Thickness(7 * BookmarkScale, 0, 7 * BookmarkScale, 0) : new Thickness(0),
            Background = handle ? Brush("ButtonSelectedBrush") : TransparentBrush(),
            CanDrag = entry.Kind == RowKind.Bookmark && AppServices.Settings.Current.BookmarkDragReorderEnabled,
            AllowDrop = AppServices.Settings.Current.BookmarkDragReorderEnabled,
            Tag = entry.Kind,
            Child = CreateContent(entry, full)
        };
        ToolTipService.SetToolTip(row, EntryTitle(entry));
        if (!handle)
        {
            row.PointerEntered += (_, _) => row.Background = Brush("ButtonHoverBrush");
            row.PointerExited += (_, _) => row.Background = TransparentBrush();
            row.Tapped += (_, _) => OnRowTapped(row, entry);
            row.RightTapped += (_, args) =>
            {
                if (entry.Bookmark is { } bookmark)
                    _owner.ShowFloatingBookmarkContextMenu(row, bookmark, args);
            };
        }
        row.DragOver += (_, args) =>
        {
            if (!AppServices.Settings.Current.BookmarkDragReorderEnabled || !args.DataView.Contains(StandardDataFormats.Text)) return;
            args.Handled = true;
            args.AcceptedOperation = DataPackageOperation.Move;
            args.DragUIOverride.IsCaptionVisible = args.DragUIOverride.IsGlyphVisible = false;
            if (entry.Bookmark is null) return;
            var after = SidebarLayoutPolicy.InsertAfter(AppServices.Settings.Current.Bookmarks.FirstOrDefault(bookmark => bookmark.ShowInSidebar && bookmark.ParentId is null)?.Id == entry.Bookmark.Id, args.GetPosition(row).Y, row.ActualHeight);
            row.BorderBrush = Brush("GranblueAccentBrush");
            row.BorderThickness = after ? new Thickness(0, 0, 0, 2) : new Thickness(0, 2, 0, 0);
        };
        row.DragLeave += (_, _) => row.BorderThickness = restingBorder;
        row.Drop += async (_, args) => await DropOnRowAsync(row, entry, args);
        if (entry.Bookmark is { } dragged)
        {
            ButtonDragStarter.Attach(row, ex => AppServices.Log($"Bookmark drag failed: {ex}"));
            void StartDrag(DragStartingEventArgs args)
            {
                if (!AppServices.Settings.Current.BookmarkDragReorderEnabled) { args.Cancel = true; return; }
                args.Data.SetText(dragged.Id);
                args.Data.RequestedOperation = DataPackageOperation.Move;
            }
            row.DragStarting += (_, args) => StartDrag(args);
            if (row.Child is UIElement child)
            {
                child.CanDrag = AppServices.Settings.Current.BookmarkDragReorderEnabled;
                child.DragStarting += (_, args) => StartDrag(args);
            }
        }
        if (handle)
        {
            row.PointerEntered += (_, _) => row.Background = Brush("ButtonSelectedHoverBrush");
            row.PointerExited += (_, _) => row.Background = Brush("ButtonSelectedBrush");
            row.PointerPressed += Handle_OnPointerPressed;
            row.PointerMoved += Handle_OnPointerMoved;
            row.PointerReleased += (_, args) => StopDragging(row, args.Pointer);
            row.PointerCanceled += (_, args) => StopDragging(row, args.Pointer);
            row.PointerCaptureLost += (_, _) => _dragPointerId = null;
        }
        return row;
    }

    private void OnRowTapped(Border row, Entry entry)
    {
        switch (entry.Kind)
        {
            case RowKind.Bookmarks: _owner.ShowFloatingBookmarkMenu(row); break;
            case RowKind.Add: _owner.AddFloatingBookmark(); break;
            case RowKind.Overflow:
                _owner.ShowFloatingBookmarkOverflowMenu(row, entry.OverflowSkip); break;
            case RowKind.Bookmark when entry.Bookmark is { IsFolder: true } folder:
                _owner.ShowFloatingFolderMenu(row, folder); break;
            case RowKind.Bookmark when entry.Bookmark is { } bookmark:
                _owner.OpenFloatingBookmark(bookmark); break;
        }
    }

    private async Task DropOnRowAsync(Border row, Entry entry, DragEventArgs args)
    {
        if (!AppServices.Settings.Current.BookmarkDragReorderEnabled || !args.DataView.Contains(StandardDataFormats.Text)) return;
        var deferral = args.GetDeferral();
        args.Handled = true;
        try
        {
            var id = await args.DataView.GetTextAsync();
            if (entry.Bookmark is not { } target)
            {
                await _owner.PinFloatingBookmarkAsync(id);
                return;
            }
            var list = AppServices.Settings.Current.Bookmarks;
            var source = list.FirstOrDefault(bookmark => bookmark.Id == id);
            if (source is null || source == target) return;
            var insertAfter = SidebarLayoutPolicy.InsertAfter(list.FirstOrDefault(bookmark => bookmark.ShowInSidebar && bookmark.ParentId is null)?.Id == target.Id,
                args.GetPosition(row).Y, row.ActualHeight);
            source.ShowInSidebar = true;
            list.Remove(source);
            list.Insert(list.IndexOf(target) +
                (insertAfter ? 1 : 0), source);
            await AppServices.Settings.SaveAsync();
            _owner.FloatingBookmarksChanged();
        }
        finally
        {
            deferral.Complete();
            row.BorderThickness = entry.Kind == RowKind.Handle
                ? AppServices.Settings.Current.BookmarkFloatDragHandleOnTop
                    ? new Thickness(0, 0, 0, 1) : new Thickness(0, 1, 0, 0)
                : new Thickness(0);
        }
    }

    private FrameworkElement CreateContent(Entry entry, bool full)
    {
        if (entry.Kind == RowKind.Handle)
        {
            var dots = new StackPanel
            {
                Orientation = Orientation.Horizontal,
                Spacing = 2 * BookmarkScale,
                HorizontalAlignment = HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Center
            };
            for (var i = 0; i < 3; i++)
                dots.Children.Add(new Border
                {
                    Width = 2.5 * BookmarkScale, Height = 2.5 * BookmarkScale, CornerRadius = new CornerRadius(1.25 * BookmarkScale),
                    Background = Brush("SecondaryTextBrush")
                });
            return dots;
        }
        var content = new Grid
        {
            ColumnSpacing = full ? 6 * BookmarkScale : 0,
            HorizontalAlignment = full ? HorizontalAlignment.Stretch :
                AppServices.Settings.Current.BookmarkFloatDocked &&
                AppServices.Settings.Current.BookmarkFloatDisplay != BookmarkFloatDisplay.Icons &&
                CurrentDockSide == TarouDockMode.Left
                    ? HorizontalAlignment.Right : HorizontalAlignment.Left,
            VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(0)
        };
        var iconOnRight = AppServices.Settings.Current.BookmarkFloatDocked &&
            AppServices.Settings.Current.BookmarkFloatDisplay != BookmarkFloatDisplay.Icons &&
            CurrentDockSide == TarouDockMode.Left;
        var showIcon = entry.Kind != RowKind.Bookmark || !full || _hoverExpanded ||
            AppServices.Settings.Current.BookmarkFloatShowIcons;
        content.ColumnDefinitions.Add(new ColumnDefinition
        {
            Width = iconOnRight
                ? full ? new GridLength(1, GridUnitType.Star) : new GridLength(0)
                : new GridLength(16 * BookmarkScale)
        });
        content.ColumnDefinitions.Add(new ColumnDefinition
        {
            Width = iconOnRight ? new GridLength(16 * BookmarkScale)
                : full ? new GridLength(1, GridUnitType.Star) : new GridLength(0)
        });
        var icon = entry.Bookmark is { } bookmark
            ? CreateBookmarkIcon(bookmark)
            : ColorfulIcons.Create(entry.Kind switch
            {
                RowKind.Bookmarks => SidebarIconKind.Bookmarks,
                RowKind.Add => SidebarIconKind.Favorite,
                _ => SidebarIconKind.More
            }, 16 * BookmarkScale);
        icon.Tag = "floating-icon";
        icon.HorizontalAlignment = HorizontalAlignment.Center;
        icon.Visibility = showIcon ? Visibility.Visible : Visibility.Collapsed;
        Grid.SetColumn(icon, iconOnRight ? 1 : 0);
        content.Children.Add(icon);
        var label = new TextBlock
        {
            Text = EntryTitle(entry), FontSize = 12 * BookmarkScale,
            Tag = "floating-label",
            FontWeight = Microsoft.UI.Text.FontWeights.Normal,
            TextTrimming = TextTrimming.CharacterEllipsis,
            TextWrapping = TextWrapping.NoWrap,
            Foreground = Brush("PrimaryTextBrush"),
            TextAlignment = iconOnRight ? TextAlignment.Right : TextAlignment.Left,
            HorizontalAlignment = HorizontalAlignment.Stretch,
            VerticalAlignment = VerticalAlignment.Center,
            Visibility = full ? Visibility.Visible : Visibility.Collapsed
        };
        Grid.SetColumn(label, iconOnRight ? 0 : 1);
        content.Children.Add(label);
        return content;
    }

    private static FrameworkElement CreateBookmarkIcon(Bookmark bookmark)
    {
        return (FrameworkElement)BookmarkVisuals.Create(bookmark, Scaled(16));
    }

    private static string EntryTitle(Entry entry) => entry.Kind == RowKind.Bookmark
        ? entry.Title
        : LocalizationService.Translate(entry.Title, AppServices.Settings.Current.Language);

    private bool IsFull(AppSettings settings) =>
        settings.BookmarkFloatDisplay == BookmarkFloatDisplay.Full ||
        settings.BookmarkFloatDisplay == BookmarkFloatDisplay.Icons && _hoverExpanded;

    private int CurrentWidth(AppSettings settings)
    {
        var desired = IsFull(settings)
            ? Math.Clamp(Scaled(settings.BookmarkFloatFullWidth), MinFullWidth, MaxFullWidth)
            : MinIconWidth;
        if (!settings.BookmarkFloatDocked || !settings.AutoFlipDockedPanels) return desired;
        var work = DisplayArea.GetFromWindowId(_owner.AppWindow.Id, DisplayAreaFallback.Nearest).WorkArea;
        var (ownerLeft, ownerRight) = OwnerEdges();
        var side = ChooseDockSide(settings, work, ownerLeft, ownerRight);
        var leftOpensRight = side == TarouDockMode.Left &&
            settings.BookmarkFloatDisplay == BookmarkFloatDisplay.Icons;
        var collapsedLeft = ownerLeft - (int)Math.Ceiling(MinIconWidth * WindowInterop.GetDpiScale(_hwnd)) + 2;
        var availablePx = leftOpensRight
            ? work.X + work.Width - collapsedLeft
            : side == TarouDockMode.Left
            ? ownerLeft - work.X + 2 : work.X + work.Width - ownerRight + 2;
        return Math.Max(MinIconWidth, Math.Min(desired,
            (int)Math.Floor(availablePx / WindowInterop.GetDpiScale(_hwnd))));
    }

    private (int Left, int Right) OwnerEdges()
    {
        var left = _owner.AppWindow.Position.X;
        var right = left + _owner.AppWindow.Size.Width;
        if (WindowInterop.TryGetVisibleBounds(WindowNative.GetWindowHandle(_owner), out var visible))
            return (visible.X, visible.X + visible.Width);
        return (left, right);
    }

    private TarouDockMode ChooseDockSide(AppSettings settings, RectInt32 work,
        int ownerLeft, int ownerRight)
    {
        if (_resizePointerId.HasValue) return _resizeStartSide;
        var preferred = ResolveSide(settings);
        if (!settings.BookmarkFloatDocked || !settings.AutoFlipDockedPanels) return preferred;
        // Choose using the expanded width even while collapsed, so hover cannot flip sides.
        var expandedWidth = (int)Math.Ceiling(Math.Clamp(Scaled(settings.BookmarkFloatFullWidth),
            MinFullWidth, MaxFullWidth) * WindowInterop.GetDpiScale(_hwnd));
        var leftRequired = settings.BookmarkFloatDisplay == BookmarkFloatDisplay.Icons
            ? (int)Math.Ceiling(MinIconWidth * WindowInterop.GetDpiScale(_hwnd))
            : expandedWidth;
        var leftFits = ownerLeft - leftRequired + 2 >= work.X;
        var rightFits = ownerRight - 2 + expandedWidth <= work.X + work.Width;
        return DockedPanelPlacementPolicy.ChooseSide(preferred, leftFits, rightFits,
            ownerLeft - work.X, work.X + work.Width - ownerRight, settings.AutoFlipDockedPanels);
    }

    private void SetHoverExpanded(bool expanded)
    {
        if (expanded) _collapseTimer.Stop();
        if (_closed || _resizePointerId.HasValue ||
            (!expanded && _openBookmarkMenus > 0) ||
            AppServices.Settings.Current.BookmarkFloatDisplay != BookmarkFloatDisplay.Icons ||
            _hoverExpanded == expanded) return;
        _hoverExpanded = expanded;
        RefreshBookmarks();
    }

    public void HoldExpandedForMenu(MenuFlyout flyout)
    {
        _openBookmarkMenus++;
        flyout.Closed += (_, _) =>
        {
            // Do not resize the owning window during the native flyout's close event.
            DispatcherQueue.TryEnqueue(() =>
            {
                _openBookmarkMenus = Math.Max(0, _openBookmarkMenus - 1);
                if (_openBookmarkMenus == 0 && !IsCursorOverWindow())
                    ScheduleCollapse();
            });
        };
    }

    private void ScheduleCollapse()
    {
        _collapseTimer.Stop();
        _collapseTimer.Start();
    }

    private bool IsCursorOverWindow()
    {
        if (!WindowInterop.TryGetCursorPosition(out var cursor)) return false;
        var position = AppWindow.Position;
        var size = AppWindow.Size;
        return cursor.X >= position.X && cursor.X < position.X + size.Width &&
            cursor.Y >= position.Y && cursor.Y < position.Y + size.Height;
    }

    private void ApplyRowWidths(int width)
    {
        var itemWidth = Math.Max(0, width - 10 * BookmarkScale - (_flatEdge == WindowFlatEdge.None ? 2 : 1));
        foreach (var row in _rows.Children.OfType<Border>())
            if (row.Width != itemWidth) row.Width = itemWidth;
        if (_handleRow is not null)
        {
            var handleWidth = Math.Max(0, width - (_flatEdge == WindowFlatEdge.None ? 2 : 1));
            if (_handleRow.Width != handleWidth) _handleRow.Width = handleWidth;
        }
    }

    private static void SetRowHeight(RowDefinition row, GridLength desired)
    {
        if (row.Height.Value != desired.Value || row.Height.GridUnitType != desired.GridUnitType)
            row.Height = desired;
    }

    private void OnDragOver(object sender, DragEventArgs args)
    {
        if (!AppServices.Settings.Current.BookmarkDragReorderEnabled) return;
        args.DragUIOverride.IsCaptionVisible = args.DragUIOverride.IsGlyphVisible = false;
        if (args.DataView.Contains(StandardDataFormats.Text))
            args.AcceptedOperation = DataPackageOperation.Move;
    }

    private async void OnDrop(object sender, DragEventArgs args)
    {
        if (!AppServices.Settings.Current.BookmarkDragReorderEnabled || !args.DataView.Contains(StandardDataFormats.Text)) return;
        var deferral = args.GetDeferral();
        args.Handled = true;
        try { await _owner.PinFloatingBookmarkAsync(await args.DataView.GetTextAsync()); }
        finally { deferral.Complete(); }
    }

    private void Owner_OnChanged(AppWindow sender, AppWindowChangedEventArgs args)
    {
        if (args.DidSizeChange) RefreshBookmarks();
        else if (args.DidPositionChange)
        {
            var settings = AppServices.Settings.Current;
            var work = DisplayArea.GetFromWindowId(sender.Id, DisplayAreaFallback.Nearest).WorkArea;
            var (left, right) = OwnerEdges();
            if (ChooseDockSide(settings, work, left, right) != CurrentDockSide) RefreshBookmarks();
            else RefreshPosition();
        }
    }

    public void RefreshPosition() => PositionAndResize(null);

    private void PositionAndResize(SizeInt32? requestedSize)
    {
        if (_closed || _positioning) return;
        _positioning = true;
        try
        {
            var settings = AppServices.Settings.Current;
            var owner = _owner.AppWindow;
            var work = DisplayArea.GetFromWindowId(owner.Id, DisplayAreaFallback.Nearest).WorkArea;
            var (ownerLeft, ownerRight) = OwnerEdges();
            var width = requestedSize?.Width ?? AppWindow.Size.Width;
            var height = requestedSize?.Height ?? AppWindow.Size.Height;
            var side = ChooseDockSide(settings, work, ownerLeft, ownerRight);
            var leftOpensRight = settings.BookmarkFloatDocked &&
                settings.BookmarkFloatDisplay == BookmarkFloatDisplay.Icons &&
                side == TarouDockMode.Left;
            CurrentDockSide = side;
            if (!settings.BookmarkFloatDocked && _lastDocked && _hasPositioned)
            {
                settings.BookmarkFloatOffsetX = AppWindow.Position.X - owner.Position.X;
                settings.BookmarkFloatOffsetY = AppWindow.Position.Y - owner.Position.Y;
            }
            else if (!settings.BookmarkFloatDocked && !_hasPositioned && settings.BookmarkFloatOffsetX == 0)
                settings.BookmarkFloatOffsetX =
                    (side == TarouDockMode.Left ? ownerLeft - width + 2 : ownerRight - 2) - owner.Position.X;
            var x = settings.BookmarkFloatDocked
                ? side == TarouDockMode.Left
                    ? ownerLeft - (leftOpensRight
                        ? (int)Math.Ceiling(MinIconWidth * WindowInterop.GetDpiScale(_hwnd))
                        : width) + 2
                    : ownerRight - 2
                : owner.Position.X + (int)Math.Round(settings.BookmarkFloatOffsetX);
            var y = owner.Position.Y + (int)Math.Round(settings.BookmarkFloatOffsetY);
            if (settings.BookmarkFloatDocked)
                y = Math.Clamp(y, owner.Position.Y,
                    Math.Max(owner.Position.Y, owner.Position.Y + owner.Size.Height - height));
            // Free-floating windows stay reachable; locked-side docked windows may extend off-screen.
            x = DockedPanelPlacementPolicy.ConstrainX(x, width, work.X, work.Width,
                !settings.BookmarkFloatDocked || settings.AutoFlipDockedPanels);
            y = Math.Clamp(y, work.Y, Math.Max(work.Y, work.Y + work.Height - height));
            if (requestedSize is { } targetSize &&
                (AppWindow.Size.Width != width || AppWindow.Size.Height != height))
                AppWindow.MoveAndResize(new RectInt32(x, y, targetSize.Width, targetSize.Height));
            else if (AppWindow.Position.X != x || AppWindow.Position.Y != y)
                AppWindow.Move(new PointInt32(x, y));
            var alignment = side == TarouDockMode.Left && !leftOpensRight
                ? HorizontalAlignment.Right : HorizontalAlignment.Left;
            foreach (var row in _rows.Children.OfType<Border>())
                if (row.HorizontalAlignment != alignment) row.HorizontalAlignment = alignment;
            var gripOnLeft = settings.BookmarkFloatDocked && side == TarouDockMode.Left && !leftOpensRight;
            var gripColumn = gripOnLeft ? 0 : 1;
            if (Grid.GetColumn(_resizeGrip) != gripColumn)
            {
                _layout.ColumnDefinitions[0].Width = gripOnLeft
                    ? new GridLength(10 * BookmarkScale) : new GridLength(1, GridUnitType.Star);
                _layout.ColumnDefinitions[1].Width = gripOnLeft
                    ? new GridLength(1, GridUnitType.Star) : new GridLength(10 * BookmarkScale);
                Grid.SetColumn(_resizeGrip, gripColumn);
                Grid.SetColumn(_rows, gripOnLeft ? 1 : 0);
                _resizeGrip.HorizontalAlignment = gripOnLeft
                    ? HorizontalAlignment.Left : HorizontalAlignment.Right;
            }
            ApplyContentAlignment(gripOnLeft);
            var adjacent = leftOpensRight || Math.Abs(x + width - ownerLeft) <= 8 ? TarouDockMode.Left :
                Math.Abs(x - ownerRight) <= 8 ? TarouDockMode.Right : TarouDockMode.None;
            UpdateDockShape(settings.BookmarkFloatDocked && !leftOpensRight
                ? adjacent : TarouDockMode.None);
            UpdateWindowShape();
            BrowserPopupService.SetBookmarkDockSpan(adjacent == TarouDockMode.None ? null : owner,
                adjacent, adjacent == TarouDockMode.None ? 0 :
                    (leftOpensRight
                        ? (int)Math.Ceiling(MinIconWidth * WindowInterop.GetDpiScale(_hwnd))
                        : (int)Math.Ceiling(CurrentWidth(settings) * WindowInterop.GetDpiScale(_hwnd))) - 2);
            _lastDocked = settings.BookmarkFloatDocked;
            _hasPositioned = true;
        }
        finally { _positioning = false; }
    }

    private void ApplyContentAlignment(bool iconOnRight)
    {
        var full = IsFull(AppServices.Settings.Current);
        var mode = (iconOnRight ? 1 : 0) + (full ? 2 : 0);
        if (_contentAlignmentMode == mode) return;
        _contentAlignmentMode = mode;
        foreach (var row in _rows.Children.OfType<Border>())
        {
            if (row.Child is not Grid content) continue;
            var icon = content.Children.OfType<FrameworkElement>()
                .FirstOrDefault(child => Equals(child.Tag, "floating-icon"));
            var label = content.Children.OfType<TextBlock>()
                .FirstOrDefault(child => Equals(child.Tag, "floating-label"));
            if (content.ColumnDefinitions.Count != 2 || label is null) continue;
            content.ColumnSpacing = full ? 6 * BookmarkScale : 0;
            content.HorizontalAlignment = full ? HorizontalAlignment.Stretch :
                iconOnRight ? HorizontalAlignment.Right : HorizontalAlignment.Left;
            label.Visibility = full ? Visibility.Visible : Visibility.Collapsed;
            if (!full)
            {
                content.Margin = new Thickness(0);
            }
            content.ColumnDefinitions[0].Width = iconOnRight
                ? full ? new GridLength(1, GridUnitType.Star) : new GridLength(0)
                : new GridLength(16 * BookmarkScale);
            content.ColumnDefinitions[1].Width = iconOnRight
                ? new GridLength(16 * BookmarkScale)
                : full ? new GridLength(1, GridUnitType.Star) : new GridLength(0);
            if (icon is not null) Grid.SetColumn(icon, iconOnRight ? 1 : 0);
            if (icon is not null) icon.Visibility = row.Tag is not RowKind.Bookmark || !full ||
                AppServices.Settings.Current.BookmarkFloatShowIcons
                ? Visibility.Visible : Visibility.Collapsed;
            Grid.SetColumn(label, iconOnRight ? 0 : 1);
            label.TextAlignment = iconOnRight ? TextAlignment.Right : TextAlignment.Left;
        }
    }

    private void UpdateDockShape(TarouDockMode adjacent)
    {
        var flatEdge = adjacent switch
        {
            TarouDockMode.Left => WindowFlatEdge.Right,
            TarouDockMode.Right => WindowFlatEdge.Left,
            _ => WindowFlatEdge.None
        };
        if (_flatEdge == flatEdge && _edgeScale == BookmarkScale) return;
        _flatEdge = flatEdge;
        _edgeScale = BookmarkScale;
        _surface.CornerRadius = flatEdge switch
        {
            WindowFlatEdge.Left => new CornerRadius(0, 8 * BookmarkScale, 8 * BookmarkScale, 0),
            WindowFlatEdge.Right => new CornerRadius(8 * BookmarkScale, 0, 0, 8 * BookmarkScale),
            _ => new CornerRadius(8 * BookmarkScale)
        };
        _surface.BorderThickness = flatEdge switch
        {
            WindowFlatEdge.Left => new Thickness(0, 1, 1, 1),
            WindowFlatEdge.Right => new Thickness(1, 1, 0, 1),
            _ => new Thickness(1)
        };
        ApplyRowWidths(CurrentWidth(AppServices.Settings.Current));
    }

    private void UpdateWindowShape()
    {
        if (_closed) return;
        var size = AppWindow.Size;
        if (size.Width <= 0 || size.Height <= 0) return;
        var diameter = Math.Max(1, (int)Math.Round(16 * BookmarkScale * WindowInterop.GetDpiScale(_hwnd)));
        var shape = (size.Width, size.Height, diameter, _flatEdge);
        if (_windowShape == shape) return;
        // A XAML Border rounds its own brush, but does not clip the HWND backdrop
        // or child content. Keep both native surfaces on the same scaled outline.
        if (WindowInterop.SetRoundedRegions(_hwnd,
            [new RectInt32(0, 0, size.Width, size.Height)], diameter, _flatEdge))
            _windowShape = shape;
    }

    private static TarouDockMode ResolveSide(AppSettings settings) => settings.BookmarkFloatSide switch
    {
        BookmarkFloatSide.Left => TarouDockMode.Left,
        BookmarkFloatSide.Right => TarouDockMode.Right,
        _ => settings.SidebarOnLeft ? TarouDockMode.Right : TarouDockMode.Left
    };

    private void ResizeGrip_OnPointerPressed(object sender, PointerRoutedEventArgs args)
    {
        if (!args.GetCurrentPoint(_resizeGrip).Properties.IsLeftButtonPressed ||
            !WindowInterop.TryGetCursorPosition(out var cursor) ||
            !_resizeGrip.CapturePointer(args.Pointer)) return;
        var settings = AppServices.Settings.Current;
        _resizePointerId = args.Pointer.PointerId;
        _resizeStartCursor = cursor;
        _resizeStartWidth = CurrentWidth(settings);
        _resizeStartOffsetX = settings.BookmarkFloatOffsetX;
        _resizeStartSide = AppServices.Settings.Current.BookmarkFloatDocked
            ? CurrentDockSide : TarouDockMode.Right;
        args.Handled = true;
    }

    private void ResizeGrip_OnPointerMoved(object sender, PointerRoutedEventArgs args)
    {
        WindowInterop.ShowHorizontalResizeCursor();
        if (_resizePointerId != args.Pointer.PointerId) return;
        if (!args.GetCurrentPoint(_resizeGrip).Properties.IsLeftButtonPressed)
        {
            StopResizing(args.Pointer);
            return;
        }
        if (!WindowInterop.TryGetCursorPosition(out var cursor)) return;
        var settings = AppServices.Settings.Current;
        var scale = WindowInterop.GetDpiScale(_hwnd);
        var delta = (cursor.X - _resizeStartCursor.X) / scale;
        var full = IsFull(settings);
        var opensRight = settings.BookmarkFloatDisplay == BookmarkFloatDisplay.Icons;
        var width = Math.Clamp((int)Math.Round(_resizeStartWidth +
            (_resizeStartSide == TarouDockMode.Left && !opensRight ? -delta : delta)),
            full ? MinFullWidth : MinIconWidth,
            full ? MaxFullWidth : MaxIconWidth);
        if (width == CurrentWidth(settings)) return;
        if (full) settings.BookmarkFloatFullWidth = (int)Math.Round(width / BookmarkScale);
        else settings.BookmarkFloatIconWidth = (int)Math.Round(width / BookmarkScale);
        if (!settings.BookmarkFloatDocked && _resizeStartSide == TarouDockMode.Left)
            settings.BookmarkFloatOffsetX = _resizeStartOffsetX - (width - _resizeStartWidth) * scale;
        RefreshBookmarks();
        args.Handled = true;
    }

    private void StopResizing(Pointer pointer)
    {
        if (_resizePointerId != pointer.PointerId) return;
        _resizePointerId = null;
        _resizeGrip.ReleasePointerCapture(pointer);
        RefreshPosition();
        _ = AppServices.Settings.SaveAsync();
    }

    private void Handle_OnPointerPressed(object sender, PointerRoutedEventArgs args)
    {
        if (sender is not Border row ||
            !args.GetCurrentPoint(row).Properties.IsLeftButtonPressed ||
            !WindowInterop.TryGetCursorPosition(out var cursor) ||
            !row.CapturePointer(args.Pointer)) return;
        _dragPointerId = args.Pointer.PointerId;
        _dragStartCursor = cursor;
        _dragStartOffsetX = AppServices.Settings.Current.BookmarkFloatOffsetX;
        _dragStartOffsetY = AppServices.Settings.Current.BookmarkFloatOffsetY;
        args.Handled = true;
    }

    private void Handle_OnPointerMoved(object sender, PointerRoutedEventArgs args)
    {
        if (sender is not Border row || _dragPointerId != args.Pointer.PointerId) return;
        if (!args.GetCurrentPoint(row).Properties.IsLeftButtonPressed)
        {
            StopDragging(row, args.Pointer);
            return;
        }
        if (!WindowInterop.TryGetCursorPosition(out var cursor)) return;
        var settings = AppServices.Settings.Current;
        if (!settings.BookmarkFloatDocked)
            settings.BookmarkFloatOffsetX = _dragStartOffsetX + cursor.X - _dragStartCursor.X;
        var desiredY = _dragStartOffsetY + cursor.Y - _dragStartCursor.Y;
        settings.BookmarkFloatOffsetY = settings.BookmarkFloatDocked
            ? Math.Clamp(desiredY, 0, Math.Max(0, _owner.AppWindow.Size.Height - AppWindow.Size.Height))
            : desiredY;
        RefreshPosition();
        args.Handled = true;
    }

    private void StopDragging(Border row, Pointer pointer)
    {
        if (_dragPointerId != pointer.PointerId) return;
        _dragPointerId = null;
        row.ReleasePointerCapture(pointer);
        _ = AppServices.Settings.SaveAsync();
    }

    private static Brush Brush(string key) => (Brush)Application.Current.Resources[key];

    private static Brush TransparentBrush() => new SolidColorBrush(Windows.UI.Color.FromArgb(0, 0, 0, 0));

    private static Brush ThemeBrushWithAlpha(string key, byte alpha)
    {
        var color = ((SolidColorBrush)Brush(key)).Color;
        return new SolidColorBrush(Windows.UI.Color.FromArgb(alpha, color.R, color.G, color.B));
    }

    private readonly record struct Entry(RowKind Kind, Bookmark? Bookmark, string Title,
        string Glyph, int OverflowSkip);

    private enum RowKind { Handle, Bookmarks, Add, Bookmark, Overflow }

}
