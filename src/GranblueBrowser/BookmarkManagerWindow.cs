using GranblueBrowser.Interop;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.ApplicationModel.DataTransfer;
using Windows.Graphics;
using Microsoft.Windows.Storage.Pickers;
using WinRT.Interop;

namespace GranblueBrowser;

public sealed partial class BookmarkManagerWindow : Window
{
    private readonly AppSettings _settings;
    private readonly StackPanel _list = new() { Background = new SolidColorBrush(Windows.UI.Color.FromArgb(0, 0, 0, 0)) };
    private readonly Dictionary<Bookmark, Border> _rows = [];
    private readonly List<Bookmark> _drafts = [];
    private readonly TextBox _title = new() { Header = "名称" };
    private readonly TextBox _url = new() { Header = "网址", PlaceholderText = "https://…" };
    private readonly TextBox _icon = new() { Header = "图标网址或本地路径" };
    private readonly ComboBox _folder = new() { Header = "所属文件夹", HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly CheckBox _sidebar = new() { Content = "显示在侧边栏" };
    private readonly TextBlock _hint = new() { TextWrapping = TextWrapping.Wrap };
    private readonly Button _save = new() { Content = "保存修改" };
    private readonly Button _delete = new() { Content = "删除" };
    private readonly Grid _root = new();
    private readonly Grid _titleDragRegion = new();
    private readonly OverlappedPresenter? _presenter;
    private uint? _dragPointerId;
    private PointInt32 _dragStartCursor;
    private PointInt32 _dragStartWindow;
    private Bookmark? _selected;

    public void SetAlwaysOnTop(bool enabled)
    {
        if (_presenter is not null) _presenter.IsAlwaysOnTop = enabled;
    }

    public BookmarkManagerWindow(AppSettings settings, AppWindow owner, Bookmark? draft)
    {
        _settings = settings;
        WindowInterop.SetOwner(WindowNative.GetWindowHandle(this), Microsoft.UI.Win32Interop.GetWindowFromWindowId(owner.Id));
        Title = LocalizationService.Translate("Grancypher · 书签管理器", AppServices.Settings.Current.Language);
        WindowInterop.SetOpacity(WindowNative.GetWindowHandle(this), settings.WindowOpacity);
        AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "GranblueLogo.ico"));
        _presenter = AppWindow.Presenter as OverlappedPresenter;
        _presenter?.SetBorderAndTitleBar(hasBorder: true, hasTitleBar: false);
        if (_presenter is not null)
        {
            _presenter.IsResizable = true;
            _presenter.IsMaximizable = true;
        }
        var workArea = DisplayArea.GetFromWindowId(owner.Id, DisplayAreaFallback.Primary).WorkArea;
        var scale = settings.HighDpiOptimizationEnabled
            ? WindowInterop.GetDpiScale(WindowNative.GetWindowHandle(this)) : 1;
        var width = Math.Min((int)Math.Ceiling(980 * scale), Math.Max(1, workArea.Width - 40));
        var height = Math.Min((int)Math.Ceiling(840 * scale), Math.Max(1, workArea.Height - 40));
        AppWindow.Resize(new SizeInt32(width, height));
        AppWindow.Move(new PointInt32(
            Math.Clamp(owner.Position.X + (owner.Size.Width - width) / 2, workArea.X, workArea.X + workArea.Width - width),
            Math.Clamp(owner.Position.Y + (owner.Size.Height - height) / 2, workArea.Y, workArea.Y + workArea.Height - height)));
        AppearanceService.ApplyBackdrop(this, settings);
        AppearanceService.Apply(settings, _root);

        _root.Background = (Brush)Application.Current.Resources["AppSurfaceBrush"];
        _root.RowDefinitions.Add(new RowDefinition { Height = new GridLength(26) });
        _root.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        _root.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        var titleBar = new Grid
        {
            Background = (Brush)Application.Current.Resources["TitleBarBrush"],
            BorderBrush = (Brush)Application.Current.Resources["HairlineBrush"],
            BorderThickness = new Thickness(0, 0, 0, 1)
        };
        _titleDragRegion.Background = new SolidColorBrush(Windows.UI.Color.FromArgb(0, 0, 0, 0));
        _titleDragRegion.Margin = new Thickness(0, 0, 65, 0);
        _titleDragRegion.DoubleTapped += (_, _) => ToggleMaximize();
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
            Text = Title, HorizontalAlignment = HorizontalAlignment.Center,
            VerticalAlignment = VerticalAlignment.Center, FontSize = 10,
            FontWeight = Microsoft.UI.Text.FontWeights.SemiBold,
            Foreground = (Brush)Application.Current.Resources["PrimaryTextBrush"]
        });
        titleBar.Children.Add(_titleDragRegion);
        var maximize = new Button
        {
            Style = (Style)Application.Current.Resources["WindowControlButtonStyle"],
            Content = new FontIcon { Glyph = "\uE922", FontSize = 9 },
            HorizontalAlignment = HorizontalAlignment.Right, VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(0, 0, 35, 0)
        };
        ToolTipService.SetToolTip(maximize, "最大化或还原窗口");
        maximize.Click += (_, _) => ToggleMaximize();
        titleBar.Children.Add(maximize);
        var close = new Button
        {
            Style = (Style)Application.Current.Resources["WindowControlButtonStyle"],
            Background = (Brush)Application.Current.Resources["WindowControlCloseBrush"],
            Content = new FontIcon { Glyph = "\uE8BB", FontSize = 9 },
            HorizontalAlignment = HorizontalAlignment.Right, VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(0, 0, 5, 0)
        };
        ToolTipService.SetToolTip(close, "关闭书签管理器");
        close.Click += (_, _) => Close();
        titleBar.Children.Add(close);
        _root.Children.Add(titleBar);
        var toolbar = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Margin = new Thickness(14, 12, 14, 10) };
        toolbar.Children.Add(new TextBlock { Text = "书签管理", FontSize = 17, FontWeight = Microsoft.UI.Text.FontWeights.SemiBold, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 12, 0) });
        var add = new Button { Content = "新建书签" };
        add.Click += (_, _) => Add(false);
        toolbar.Children.Add(add);
        var addFolder = new Button { Content = "新建文件夹" };
        addFolder.Click += (_, _) => Add(true);
        toolbar.Children.Add(addFolder);
        Grid.SetRow(toolbar, 1);
        _root.Children.Add(toolbar);

        var body = new Grid { Margin = new Thickness(14, 0, 14, 14) };
        body.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(230) });
        body.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        body.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        body.RowDefinitions.Add(new RowDefinition { Height = new GridLength(0) });
        var listLayout = new Grid();
        listLayout.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        listLayout.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        listLayout.Children.Add(new ScrollViewer { Content = _list, VerticalScrollBarVisibility = ScrollBarVisibility.Auto });
        var rootDrop = new Border
        {
            Height = 30, Padding = new Thickness(10, 5, 10, 5), AllowDrop = true,
            Background = new SolidColorBrush(Windows.UI.Color.FromArgb(30, 90, 160, 190)),
            BorderBrush = (Brush)Application.Current.Resources["HairlineBrush"], BorderThickness = new Thickness(0, 1, 0, 0),
            Child = new TextBlock { Text = "顶层", FontSize = 11, VerticalAlignment = VerticalAlignment.Center }
        };
        rootDrop.DragOver += (_, args) =>
        {
            args.AcceptedOperation = DataPackageOperation.Move;
            args.DragUIOverride.IsCaptionVisible = args.DragUIOverride.IsGlyphVisible = false;
        };
        rootDrop.Drop += async (_, args) =>
        {
            if (!args.DataView.Contains(StandardDataFormats.Text)) return;
            var deferral = args.GetDeferral();
            args.Handled = true;
            try
            {
                var id = await args.DataView.GetTextAsync();
                var source = _settings.Bookmarks.FirstOrDefault(x => x.Id == id);
                if (source is null) return;
                source.ParentId = null;
                _settings.Bookmarks.Remove(source);
                _settings.Bookmarks.Add(source);
                Refresh();
                SelectRow(source);
                await NotifyChanged();
            }
            finally { deferral.Complete(); }
        };
        Grid.SetRow(rootDrop, 1);
        listLayout.Children.Add(rootDrop);
        var listBorder = new Border { Background = (Brush)Application.Current.Resources["CardBrush"], BorderBrush = (Brush)Application.Current.Resources["HairlineBrush"], BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(6), Child = listLayout };
        body.Children.Add(listBorder);

        var editor = new StackPanel { Spacing = 9, Margin = new Thickness(18, 6, 0, 0) };
        editor.Children.Add(_title);
        editor.Children.Add(_url);
        editor.Children.Add(_icon);
        var browse = new Button { Content = "选择本地图标文件…", HorizontalAlignment = HorizontalAlignment.Left };
        browse.Click += BrowseIcon;
        // Keep all icon actions reachable even when display scaling leaves a narrow editor.
        var iconActions = new StackPanel { Spacing = 8 };
        foreach (var button in new[] { browse, _customIcon, _defaultIcon })
        {
            button.HorizontalAlignment = HorizontalAlignment.Stretch;
            button.Content = new TextBlock { Text = (string)button.Content, TextWrapping = TextWrapping.Wrap };
        }
        iconActions.Children.Add(browse);
        _customIcon.Click += async (_, _) => await EditTextIconAsync();
        _defaultIcon.Click += (_, _) =>
        {
            _iconText = string.Empty;
            _icon.Text = string.Empty;
            UpdateIconPreview();
        };
        iconActions.Children.Add(_customIcon);
        iconActions.Children.Add(_defaultIcon);
        editor.Children.Add(iconActions);
        var iconPreviewRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 10 };
        iconPreviewRow.Children.Add(_iconPreview);
        iconPreviewRow.Children.Add(_iconHint);
        editor.Children.Add(iconPreviewRow);
        _icon.TextChanging += (_, _) =>
        {
            if (_loadingEditor) return;
            _iconText = string.Empty;
            UpdateIconPreview();
        };
        _title.TextChanged += (_, _) => UpdateIconPreview();
        editor.Children.Add(_folder);
        editor.Children.Add(_sidebar);
        var actions = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        _save.Click += Save;
        _delete.Click += Delete;
        actions.Children.Add(_save);
        actions.Children.Add(_delete);
        editor.Children.Add(actions);
        editor.Children.Add(_hint);
        var scroll = new ScrollViewer { Content = editor, HorizontalScrollMode = ScrollMode.Disabled,
            HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled };
        Grid.SetColumn(scroll, 1);
        body.Children.Add(scroll);
        body.SizeChanged += (_, _) =>
        {
            var narrow = body.ActualWidth < 600;
            body.ColumnDefinitions[0].Width = narrow ? new GridLength(1, GridUnitType.Star) : new GridLength(230);
            body.ColumnDefinitions[1].Width = narrow ? new GridLength(0) : new GridLength(1, GridUnitType.Star);
            body.RowDefinitions[0].Height = narrow ? new GridLength(Math.Min(160, body.ActualHeight * .35)) : new GridLength(1, GridUnitType.Star);
            body.RowDefinitions[1].Height = narrow ? new GridLength(1, GridUnitType.Star) : new GridLength(0);
            Grid.SetColumn(scroll, narrow ? 0 : 1);
            Grid.SetRow(scroll, narrow ? 1 : 0);
            editor.Margin = narrow ? new Thickness(0, 12, 0, 0) : new Thickness(18, 6, 0, 0);
        };
        toolbar.SizeChanged += (_, _) => toolbar.Orientation = toolbar.ActualWidth < 440
            ? Orientation.Vertical : Orientation.Horizontal;
        Grid.SetRow(body, 2);
        _root.Children.Add(body);
        Content = new Border
        {
            Background = (Brush)Application.Current.Resources["AppSurfaceBrush"],
            BorderBrush = (Brush)Application.Current.Resources["HairlineBrush"],
            BorderThickness = new Thickness(1), Child = _root
        };
        Refresh();
        if (draft is not null) SelectBookmark(draft);
        LocalizationService.Apply(_root, _settings.Language);
    }

    public event Func<Task>? Changed;

    private void ToggleMaximize()
    {
        if (_presenter?.State == OverlappedPresenterState.Maximized) _presenter.Restore();
        else _presenter?.Maximize();
    }

    public void RefreshAppearance()
    {
        Title = LocalizationService.Translate("Grancypher · 书签管理器", _settings.Language);
        WindowInterop.SetOpacity(WindowNative.GetWindowHandle(this), _settings.WindowOpacity);
        AppearanceService.Apply(_settings, _root);
        LocalizationService.Apply(_root, _settings.Language);
        AppearanceService.ApplyBackdrop(this, _settings);
        UpdateIconPreview();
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

    public void SelectBookmark(Bookmark bookmark)
    {
        if (!_settings.Bookmarks.Contains(bookmark) && !_drafts.Contains(bookmark))
        {
            _drafts.Add(bookmark);
            Refresh();
        }
        Select(bookmark);
    }

    public void RefreshBookmarks()
    {
        var selected = _selected;
        if (selected is not null && _drafts.Contains(selected)) CaptureDraft(selected);
        Refresh();
        if (selected is not null && (_settings.Bookmarks.Contains(selected) || _drafts.Contains(selected)))
            SelectBookmark(selected);
    }

    private async Task NotifyChanged()
    {
        if (Changed is { } callback) await callback();
    }

    private void Refresh()
    {
        _list.Children.Clear();
        _rows.Clear();
        foreach (var bookmark in ChildrenOf(null)) AddRow(bookmark, 0, new HashSet<string>());
        _folder.Items.Clear();
        _folder.Items.Add(new ComboBoxItem { Content = "顶层", Tag = null });
        foreach (var folder in ChildrenOf(null).Where(x => x.IsFolder && !_drafts.Contains(x)))
            AddFolderOption(folder, 0, new HashSet<string>());
        LocalizationService.Apply(_root, _settings.Language);
    }

    private IEnumerable<Bookmark> ChildrenOf(string? parentId) =>
        _settings.Bookmarks.Concat(_drafts).Where(x => x.ParentId == parentId);

    private void AddRow(Bookmark bookmark, int depth, HashSet<string> ancestors)
    {
        if (!ancestors.Add(bookmark.Id)) return;
        var isDraft = _drafts.Contains(bookmark);
        var label = new Grid { CanDrag = !isDraft, Background = new SolidColorBrush(Windows.UI.Color.FromArgb(0, 0, 0, 0)) };
        label.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(depth * 15 + 18) });
        label.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(20) });
        label.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        label.Children.Add(new TextBlock { Text = "⋮", FontSize = 14, Opacity = .55, Margin = new Thickness(depth * 15, 0, 0, 0), VerticalAlignment = VerticalAlignment.Center });
        var icon = bookmark.IsFolder && string.IsNullOrWhiteSpace(bookmark.IconText)
            ? new FontIcon { Glyph = "\uE8B7", FontSize = 12, Foreground = (Brush)Application.Current.Resources["GranblueAccentBrush"] }
            : BookmarkVisuals.Create(bookmark, 14);
        Grid.SetColumn((FrameworkElement)icon, 1);
        label.Children.Add(icon);
        var title = new TextBlock { Text = bookmark.Title, Tag = "user-content", VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis };
        Grid.SetColumn(title, 2);
        label.Children.Add(title);
        label.DragStarting += (_, args) =>
        {
            args.Data.SetText(bookmark.Id);
            args.Data.RequestedOperation = DataPackageOperation.Move;
            AppServices.Log($"Bookmark drag started: {bookmark.Id}");
        };
        var row = new Border
        {
            Tag = bookmark, Child = label, MinHeight = 32, Padding = new Thickness(6, 2, 4, 2),
            Background = new SolidColorBrush(Windows.UI.Color.FromArgb(0, 0, 0, 0)),
            CornerRadius = new CornerRadius(4), AllowDrop = !isDraft, CanDrag = !isDraft
        };
        row.Tapped += (_, _) => Select(bookmark);
        row.RightTapped += (_, args) =>
        {
            Select(bookmark);
            if (isDraft) { args.Handled = true; return; }
            var siblings = ChildrenOf(bookmark.ParentId).Where(x => !_drafts.Contains(x)).ToList();
            var index = siblings.IndexOf(bookmark);
            var menu = new MenuFlyout();
            var up = new MenuFlyoutItem { Text = "上移", IsEnabled = index > 0 };
            up.Click += async (_, _) => await MoveBookmarkAsync(bookmark.Id, siblings[index - 1], 0, 32);
            var down = new MenuFlyoutItem { Text = "下移", IsEnabled = index < siblings.Count - 1 };
            down.Click += async (_, _) => await MoveBookmarkAsync(bookmark.Id, siblings[index + 1], 32, 32);
            menu.Items.Add(up);
            menu.Items.Add(down);
            LocalizationService.ApplyMenu(menu, _settings.Language);
            menu.ShowAt(row);
            args.Handled = true;
        };
        row.DragStarting += (_, args) =>
        {
            args.Data.SetText(bookmark.Id);
            args.Data.RequestedOperation = DataPackageOperation.Move;
            AppServices.Log($"Bookmark drag started: {bookmark.Id}");
        };
        row.DragOver += (_, args) =>
        {
            args.AcceptedOperation = DataPackageOperation.Move;
            var y = args.GetPosition(row).Y;
            var intoFolder = bookmark.IsFolder && y >= row.ActualHeight * .25 && y <= row.ActualHeight * .75;
            row.Background = (Brush)Application.Current.Resources["ButtonHoverBrush"];
            row.BorderBrush = (Brush)Application.Current.Resources["GranblueAccentBrush"];
            row.BorderThickness = intoFolder ? new Thickness(1) : y < row.ActualHeight / 2
                ? new Thickness(0, 2, 0, 0) : new Thickness(0, 0, 0, 2);
            args.DragUIOverride.IsCaptionVisible = args.DragUIOverride.IsGlyphVisible = false;
        };
        row.DragLeave += (_, _) =>
        {
            row.BorderThickness = new Thickness(0);
            row.Background = ReferenceEquals(_selected, bookmark)
                ? (Brush)Application.Current.Resources["ButtonSelectedBrush"]
                : new SolidColorBrush(Windows.UI.Color.FromArgb(0, 0, 0, 0));
        };
        row.Drop += async (_, args) =>
        {
            if (!args.DataView.Contains(StandardDataFormats.Text)) return;
            var deferral = args.GetDeferral();
            args.Handled = true;
            try
            {
                var id = await args.DataView.GetTextAsync();
                row.BorderThickness = new Thickness(0);
                await MoveBookmarkAsync(id, bookmark, args.GetPosition(row).Y, row.ActualHeight);
            }
            finally { deferral.Complete(); }
        };
        _rows[bookmark] = row;
        _list.Children.Add(row);
        if (bookmark.IsFolder)
            foreach (var child in ChildrenOf(bookmark.Id)) AddRow(child, depth + 1, new HashSet<string>(ancestors));
    }

    private void AddFolderOption(Bookmark folder, int depth, HashSet<string> ancestors)
    {
        if (!ancestors.Add(folder.Id)) return;
        _folder.Items.Add(new ComboBoxItem { Content = new string('　', depth) + folder.Title, Tag = folder.Id });
        foreach (var child in ChildrenOf(folder.Id).Where(x => x.IsFolder && !_drafts.Contains(x)))
            AddFolderOption(child, depth + 1, new HashSet<string>(ancestors));
    }

    private bool IsDescendantOf(Bookmark candidate, Bookmark parent)
    {
        var currentId = candidate.ParentId;
        var visited = new HashSet<string>();
        while (currentId is not null && visited.Add(currentId))
        {
            if (currentId == parent.Id) return true;
            currentId = _settings.Bookmarks.FirstOrDefault(x => x.Id == currentId)?.ParentId;
        }
        return false;
    }

    private async Task MoveBookmarkAsync(string sourceId, Bookmark target, double y, double height)
    {
        var source = _settings.Bookmarks.FirstOrDefault(x => x.Id == sourceId);
        if (source is null || source == target || IsDescendantOf(target, source)) return;
        AppServices.Log($"Bookmark dropped: {source.Id} onto {target.Id}, y={y:F0}/{height:F0}");
        var insideFolder = target.IsFolder && y >= height * .25 && y <= height * .75;
        if (insideFolder)
        {
            source.ParentId = target.Id;
            source.ShowInSidebar = false;
            _settings.Bookmarks.Remove(source);
            _settings.Bookmarks.Insert(_settings.Bookmarks.IndexOf(target) + 1, source);
        }
        else
        {
            source.ParentId = target.ParentId;
            _settings.Bookmarks.Remove(source);
            var targetIndex = _settings.Bookmarks.IndexOf(target);
            _settings.Bookmarks.Insert(targetIndex + (y >= height / 2 ? 1 : 0), source);
        }
        Refresh();
        SelectRow(source);
        await NotifyChanged();
    }

    private void SelectRow(Bookmark bookmark)
    {
        Select(bookmark);
    }

    private void Select(Bookmark? bookmark)
    {
        if (_selected is not null && !ReferenceEquals(_selected, bookmark) && _drafts.Contains(_selected))
            CaptureDraft(_selected);
        _selected = bookmark;
        foreach (var (entry, row) in _rows)
            row.Background = ReferenceEquals(entry, bookmark)
                ? (Brush)Application.Current.Resources["ButtonSelectedBrush"]
                : new SolidColorBrush(Windows.UI.Color.FromArgb(0, 0, 0, 0));
        var enabled = bookmark is not null;
        _customIcon.IsEnabled = _defaultIcon.IsEnabled = enabled;
        _title.IsEnabled = _url.IsEnabled = _icon.IsEnabled = _folder.IsEnabled = _sidebar.IsEnabled = _save.IsEnabled = _delete.IsEnabled = enabled;
        _title.Text = bookmark?.Title ?? "";
        _url.Text = bookmark?.Url ?? "";
        _loadingEditor = true;
        _icon.Text = bookmark?.IconSource ?? "";
        _iconText = bookmark?.IconText ?? string.Empty;
        _iconColor = bookmark?.IconColor ?? _settings.AccentColor;
        _loadingEditor = false;
        UpdateIconPreview();
        _url.Visibility = bookmark?.IsFolder == true ? Visibility.Collapsed : Visibility.Visible;
        _sidebar.IsChecked = bookmark?.ShowInSidebar ?? false;
        _folder.SelectedIndex = 0;
        if (bookmark is not null)
        {
            for (var i = 1; i < _folder.Items.Count; i++)
                if ((_folder.Items[i] as ComboBoxItem)?.Tag as string == bookmark.ParentId) _folder.SelectedIndex = i;
        }
        _hint.Text = "";
    }

    private void Add(bool folder)
    {
        var bookmark = new Bookmark { IsFolder = folder, Title = folder ? "新文件夹" : "新书签", ShowInSidebar = true };
        if (_selected is not null && _drafts.Contains(_selected)) CaptureDraft(_selected);
        _selected = null;
        _drafts.Add(bookmark);
        Refresh();
        Select(bookmark);
        _title.Focus(FocusState.Programmatic);
        _title.SelectAll();
    }

    private void CaptureDraft(Bookmark bookmark)
    {
        bookmark.Title = _title.Text;
        bookmark.Url = _url.Text;
        bookmark.IconSource = _icon.Text;
        bookmark.IconText = _iconText;
        bookmark.IconColor = _iconColor;
        bookmark.ShowInSidebar = _sidebar.IsChecked == true;
        bookmark.ParentId = (_folder.SelectedItem as ComboBoxItem)?.Tag as string;
        if (_rows.TryGetValue(bookmark, out var row) && row.Child is Grid label)
        {
            var title = label.Children.OfType<TextBlock>().FirstOrDefault(x => Equals(x.Tag, "user-content"));
            if (title is not null) title.Text = bookmark.Title;
        }
    }

    private async void Save(object sender, RoutedEventArgs e)
    {
        if (_selected is null) return;
        var title = _title.Text.Trim();
        if (title.Length == 0) { _hint.Text = LocalizationService.Translate("名称不能为空。", _settings.Language); return; }
        var url = _url.Text.Trim();
        if (!_selected.IsFolder && (!Uri.TryCreate(url, UriKind.Absolute, out var uri) || uri.Scheme is not ("http" or "https")))
        { _hint.Text = LocalizationService.Translate("请输入有效的 HTTP 或 HTTPS 网址。", _settings.Language); return; }
        var icon = _icon.Text.Trim();
        if (icon.Length > 0 && !File.Exists(icon) && (!Uri.TryCreate(icon, UriKind.Absolute, out var iconUri) || iconUri.Scheme is not ("http" or "https" or "file")))
        { _hint.Text = LocalizationService.Translate("图标应为网址或存在的本地文件。", _settings.Language); return; }
        _selected.Title = title;
        _selected.Url = _selected.IsFolder ? "" : url;
        _selected.IconSource = File.Exists(icon) ? new Uri(Path.GetFullPath(icon)).AbsoluteUri : icon;
        _selected.IconText = Bookmark.NormalizeIconText(_iconText);
        _selected.IconColor = _iconColor;
        _selected.ShowInSidebar = _sidebar.IsChecked == true;
        var parentId = (_folder.SelectedItem as ComboBoxItem)?.Tag as string;
        var parent = _settings.Bookmarks.FirstOrDefault(x => x.Id == parentId);
        if (parent == _selected || (parent is not null && IsDescendantOf(parent, _selected)))
        { _hint.Text = LocalizationService.Translate("不能将文件夹移入自身或下级文件夹。", _settings.Language); return; }
        _selected.ParentId = parentId;
        _drafts.Remove(_selected);
        if (!_settings.Bookmarks.Contains(_selected)) _settings.Bookmarks.Add(_selected);
        var saved = _selected;
        Refresh();
        SelectRow(saved);
        _hint.Text = "";
        await NotifyChanged();
    }

    private async void Delete(object sender, RoutedEventArgs e)
    {
        if (_selected is null) return;
        var target = _selected;
        var dialog = new ContentDialog
        {
            XamlRoot = _root.XamlRoot,
            Title = "删除书签？",
            Content = target.IsFolder ? "删除文件夹时，其下的书签也会删除。" : $"删除“{target.Title}”？",
            PrimaryButtonText = "删除",
            CloseButtonText = "取消",
            DefaultButton = ContentDialogButton.Close
        };
        LocalizationService.Apply(dialog, _settings.Language);
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        if (_drafts.Remove(target))
        {
            Refresh();
            Select(null);
            return;
        }
        var removeIds = new HashSet<string> { target.Id };
        var previousCount = -1;
        while (previousCount != removeIds.Count)
        {
            previousCount = removeIds.Count;
            foreach (var bookmark in _settings.Bookmarks)
                if (bookmark.ParentId is { } parentId && removeIds.Contains(parentId)) removeIds.Add(bookmark.Id);
        }
        _settings.Bookmarks.RemoveAll(x => removeIds.Contains(x.Id));
        Refresh();
        Select(null);
        await NotifyChanged();
    }

    private async void BrowseIcon(object sender, RoutedEventArgs e)
    {
        var picker = new FileOpenPicker(AppWindow.Id);
        foreach (var extension in new[] { ".png", ".jpg", ".jpeg", ".ico", ".webp" }) picker.FileTypeFilter.Add(extension);
        var file = await picker.PickSingleFileAsync();
        if (file is null) return;
        var targetDirectory = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Grancypher", "BookmarkIcons");
        Directory.CreateDirectory(targetDirectory);
        var destination = Path.Combine(targetDirectory, $"{Guid.NewGuid():N}{Path.GetExtension(file.Path)}");
        File.Copy(file.Path, destination);
        _icon.Text = new Uri(destination).AbsoluteUri;
    }
}
