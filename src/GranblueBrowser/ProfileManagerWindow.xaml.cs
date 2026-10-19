using GranblueBrowser.Interop;
using GranblueBrowser.Services;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Windows.Graphics;
using WinRT.Interop;

namespace GranblueBrowser;

public sealed partial class ProfileManagerWindow : Window
{
    private readonly Action<string> _launch;
    private readonly Dictionary<string, CheckBox> _choices = new(StringComparer.OrdinalIgnoreCase);
    private readonly OverlappedPresenter? _presenter;
    private bool _refreshing;
    private uint? _dragPointerId;
    private PointInt32 _dragStartCursor, _dragStartWindow;
    private string T(string text) => LocalizationService.Translate(text, AppServices.Settings.Current.Language);
    private string Label(string profile) => AppServices.Profiles.DisplayName(profile) ?? (profile == ProfileService.DefaultProfile ? T("默认配置") : profile);
    private Brush Brush(string name) => (Brush)Application.Current.Resources[name];

    public ProfileManagerWindow(AppWindow owner, Action<string> launch)
    {
        InitializeComponent();
        _launch = launch;
        AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "GranblueLogo.ico"));
        _presenter = AppWindow.Presenter as OverlappedPresenter;
        _presenter?.SetBorderAndTitleBar(true, false);
        if (_presenter is not null) { _presenter.IsMaximizable = false; _presenter.IsResizable = false; }
        var scale = WindowInterop.GetDpiScale(WindowNative.GetWindowHandle(this));
        var area = DisplayArea.GetFromWindowId(owner.Id, DisplayAreaFallback.Primary).WorkArea;
        var width = Math.Max(1, Math.Min((int)Math.Ceiling(800 * scale), area.Width - 40));
        var height = Math.Max(1, Math.Min((int)Math.Ceiling(640 * scale), area.Height - 40));
        AppWindow.MoveAndResize(new RectInt32(
            Math.Clamp(owner.Position.X + (owner.Size.Width - width) / 2, area.X, area.X + area.Width - width),
            Math.Clamp(owner.Position.Y + (owner.Size.Height - height) / 2, area.Y, area.Y + area.Height - height), width, height));
        SetAlwaysOnTop(AppServices.Settings.Current.WindowAlwaysOnTop);
        RefreshAppearance();
        RefreshProfiles();
        Activated += (_, args) => { if (args.WindowActivationState != WindowActivationState.Deactivated) RefreshProfiles(); };
    }

    public void SetAlwaysOnTop(bool enabled) { if (_presenter is not null) _presenter.IsAlwaysOnTop = enabled; }
    public void RefreshAppearance()
    {
        Title = T("Grancypher · 用户配置管理");
        AppearanceService.ApplyBackdrop(this, AppServices.Settings.Current);
        AppearanceService.Apply(AppServices.Settings.Current, RootGrid);
        LocalizationService.Apply(RootGrid, AppServices.Settings.Current.Language);
        WindowInterop.SetOpacity(WindowNative.GetWindowHandle(this), AppServices.Settings.Current.WindowOpacity);
        RefreshProfiles();
    }

    private void RefreshProfiles()
    {
        if (_refreshing) return;
        _refreshing = true;
        try
        {
            var selected = _choices.Where(pair => pair.Value.IsChecked == true).Select(pair => pair.Key).ToHashSet(StringComparer.OrdinalIgnoreCase);
            _choices.Clear();ProfilesPanel.Children.Clear();
            var startup = AppServices.Profiles.StartupProfileName;
            var profiles = AppServices.Profiles.List()
                .OrderBy(profile => profile.Equals(startup, StringComparison.OrdinalIgnoreCase) ? 0 :
                    profile.Equals(AppServices.ProfileName, StringComparison.OrdinalIgnoreCase) ? 1 : 2)
                .ThenBy(Label, StringComparer.CurrentCultureIgnoreCase).ToList();
            foreach (var profile in profiles)
            {
                var current = profile.Equals(AppServices.ProfileName, StringComparison.OrdinalIgnoreCase);
                var running = AppServices.Profiles.IsInUse(profile);
                var isDefault = profile.Equals(startup, StringComparison.OrdinalIgnoreCase);
                var canDelete = !current && !running && !isDefault && profile != ProfileService.DefaultProfile;
                // Empty WinUI checkboxes still reserve the default label width unless constrained.
                var check = new CheckBox
                {
                    IsEnabled = canDelete, IsChecked = canDelete && selected.Contains(profile),
                    Width = 24, MinWidth = 0, Padding = new Thickness(0),
                    HorizontalAlignment = HorizontalAlignment.Left, VerticalAlignment = VerticalAlignment.Center
                };
                Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(check, string.Format(T("选择配置：{0}"), Label(profile)));
                ToolTipService.SetToolTip(check, canDelete ? T("选择此配置") : T("正在使用、默认启动及初始配置不能删除。"));
                _choices[profile] = check;
                var row = new Grid { ColumnSpacing = 10 };
                row.ColumnDefinitions.Add(new() { Width = GridLength.Auto });
                row.ColumnDefinitions.Add(new() { Width = GridLength.Auto });
                row.ColumnDefinitions.Add(new() { Width = new GridLength(1, GridUnitType.Star) });
                row.ColumnDefinitions.Add(new() { Width = GridLength.Auto });
                row.ColumnDefinitions.Add(new() { Width = GridLength.Auto });
                row.Children.Add(check);
                var avatar = new Border { Width = 42, Height = 42, CornerRadius = new CornerRadius(12), Background = Brush("SidebarBrush"), Child = new FontIcon { Glyph = "\uE77B", FontSize = 20, Foreground = Brush("GranblueAccentBrush") } };
                Grid.SetColumn(avatar, 1);row.Children.Add(avatar);
                var info = new StackPanel { Spacing = 6, VerticalAlignment = VerticalAlignment.Center };
                info.Children.Add(new TextBlock { Text = Label(profile), FontSize = 14, FontWeight = Microsoft.UI.Text.FontWeights.SemiBold, Foreground = Brush("PrimaryTextBrush"), TextTrimming = TextTrimming.CharacterEllipsis });
                var badges = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 7 };
                if (current) badges.Children.Add(Badge("当前配置"));
                if (isDefault) badges.Children.Add(Badge("默认启动"));
                badges.Children.Add(new TextBlock { Text = T(running ? "正在使用" : "未运行"), FontSize = 11, Foreground = Brush("SecondaryTextBrush"), VerticalAlignment = VerticalAlignment.Center });
                info.Children.Add(badges);Grid.SetColumn(info, 2);row.Children.Add(info);
                var launch = new Button { Content = T("启动此配置"), Style = (Style)RootGrid.Resources["ProfileActionButtonStyle"], VerticalAlignment = VerticalAlignment.Center };
                launch.Click += async (_, _) => { try { _launch(profile);RefreshProfiles(); } catch (Exception ex) { await ShowError(ex.Message); } };
                Grid.SetColumn(launch, 3);row.Children.Add(launch);
                var more = new Button { Content = new FontIcon { Glyph = "\uE10C", FontSize = 13 }, Style = (Style)RootGrid.Resources["ProfileActionButtonStyle"], VerticalAlignment = VerticalAlignment.Center };
                ToolTipService.SetToolTip(more, T("管理此配置"));
                var menu = new MenuFlyout();
                var rename = new MenuFlyoutItem { Text = T("修改配置名"), Icon = new SymbolIcon(Symbol.Edit) };
                rename.Click += async (_, _) => await RenameAsync(profile);menu.Items.Add(rename);
                var makeDefault = new MenuFlyoutItem { Text = T("设为默认配置"), Icon = new SymbolIcon(Symbol.Favorite), IsEnabled = !isDefault };
                makeDefault.Click += async (_, _) => { try { AppServices.Profiles.SetStartupProfile(profile);RefreshProfiles();StatusText.Text = T("默认配置已更新，下次直接启动程序时生效。"); } catch (Exception ex) { await ShowError(ex.Message); } };
                menu.Items.Add(makeDefault);more.Flyout = menu;Grid.SetColumn(more, 4);row.Children.Add(more);
                var card = new Border { Padding = new Thickness(14), CornerRadius = new CornerRadius(10), BorderThickness = new Thickness(1), Background = Brush("CardBrush"), BorderBrush = Brush(check.IsChecked == true ? "GranblueAccentBrush" : "HairlineBrush"), Child = row };
                check.Checked += (_, _) => { card.BorderBrush = Brush("GranblueAccentBrush");if (!_refreshing) UpdateSelection(); };
                check.Unchecked += (_, _) => { card.BorderBrush = Brush("HairlineBrush");if (!_refreshing) UpdateSelection(); };
                ProfilesPanel.Children.Add(card);
            }
            StatusText.Text = string.Format(T("共 {0} 个配置 · 仅可删除未运行的非默认配置"), profiles.Count);
            UpdateSelection();
        }
        catch (Exception ex) { StatusText.Text = T(ex.Message); }
        finally { _refreshing = false; }
    }

    private Border Badge(string text) => new() { Padding = new Thickness(7, 2, 7, 2), CornerRadius = new CornerRadius(4), Background = Brush("SidebarBrush"), Child = new TextBlock { Text = T(text), FontSize = 10, Foreground = Brush("PrimaryTextBrush") } };
    private void UpdateSelection()
    {
        var count = _choices.Values.Count(check => check.IsChecked == true);
        DeleteSelectedButton.IsEnabled = count > 0;
        DeleteSelectedButton.Content = count > 0 ? string.Format(T("删除所选 ({0})"), count) : T("删除所选");
        var enabled = _choices.Values.Where(check => check.IsEnabled).ToArray();
        var previous = _refreshing;_refreshing = true;
        SelectAllBox.IsEnabled = enabled.Length > 0;
        SelectAllBox.IsChecked = enabled.Length > 0 && enabled.All(check => check.IsChecked == true);
        _refreshing = previous;
    }

    private void SelectAllBox_OnChanged(object sender, RoutedEventArgs e)
    {
        if (_refreshing) return;
        var selected = SelectAllBox.IsChecked == true;
        _refreshing = true;
        foreach (var check in _choices.Values.Where(check => check.IsEnabled)) check.IsChecked = selected;
        _refreshing = false;UpdateSelection();
    }
    private async void CreateButton_OnClick(object sender, RoutedEventArgs e)
    {
        var name = new TextBox { Header = T("用户配置名"), MaxLength = 48 };
        var error = new TextBlock { TextWrapping = TextWrapping.Wrap };
        var panel = new StackPanel { Spacing = 12 };
        panel.Children.Add(name);panel.Children.Add(new TextBlock { Text = T("新配置使用独立 Cookies，并默认共享缓存；不会复制当前账户的登录资料。"), TextWrapping = TextWrapping.Wrap });panel.Children.Add(error);
        var dialog = Dialog("新增配置", panel, "新建");string? created = null;
        dialog.PrimaryButtonClick += (_, click) => { try { created = AppServices.Profiles.CreateNamedProfile(name.Text, AppServices.Settings.Current.Language); } catch (Exception ex) { error.Text = T(ex.Message);click.Cancel = true; } };
        if (await dialog.ShowAsync() != ContentDialogResult.Primary || created is null) return;
        RefreshProfiles();
        try { _launch(created); } catch (Exception ex) { await ShowError(ex.Message); }
    }
    private async Task RenameAsync(string profile)
    {
        var name = new TextBox { Header = T("用户配置名"), Text = Label(profile), MaxLength = 48 };
        var error = new TextBlock { TextWrapping = TextWrapping.Wrap };
        var panel = new StackPanel { Spacing = 12 };
        panel.Children.Add(name);panel.Children.Add(new TextBlock { Text = T("配置名不能重复。改名不会改变资料目录、Cookies 或固定标识。使用 --profile 按名称启动时，请改用新配置名。"), TextWrapping = TextWrapping.Wrap });panel.Children.Add(error);
        var dialog = Dialog("修改配置名", panel, "保存");
        dialog.PrimaryButtonClick += (_, click) => { try { AppServices.Profiles.Rename(profile, name.Text); } catch (Exception ex) { error.Text = T(ex.Message);click.Cancel = true; } };
        await dialog.ShowAsync();RefreshProfiles();
    }
    private async void DeleteSelectedButton_OnClick(object sender, RoutedEventArgs e)
    {
        var selected = _choices.Where(pair => pair.Value.IsEnabled && pair.Value.IsChecked == true).Select(pair => pair.Key).ToArray();
        if (selected.Length == 0) return;
        var panel = new StackPanel { Spacing = 12 };
        panel.Children.Add(new TextBlock { Text = T("将删除所选配置的资料目录和 Cookies，此操作不可撤销。共享缓存将保留。"), TextWrapping = TextWrapping.Wrap });
        var deleteCache = new CheckBox { Content = T("同时删除所选配置独占的缓存文件夹"), IsChecked = false };
        panel.Children.Add(deleteCache);
        panel.Children.Add(new TextBlock { Text = T("缓存位于配置文件夹内时，需勾选删除独占缓存才能删除整个配置文件夹。"), TextWrapping = TextWrapping.Wrap });
        foreach (var profile in selected) panel.Children.Add(new TextBlock { Text = "• " + Label(profile), TextWrapping = TextWrapping.Wrap });
        var dialog = Dialog("删除所选配置？", new ScrollViewer { Content = panel, MaxHeight = 340 }, "确认删除");
        dialog.DefaultButton = ContentDialogButton.Close;
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        var failures = new List<string>();var deleted = 0;
        // Decide sharing for the whole selection before deleting any profile:
        // removing one must not make a previously shared cache eligible for deletion.
        var deleteCaches = new Dictionary<string, bool>();
        foreach (var profile in selected)
        {
            try { deleteCaches[profile] = deleteCache.IsChecked == true && !AppServices.Profiles.IsCacheShared(profile); }
            catch (Exception ex) { failures.Add(Label(profile) + "：" + T(ex.Message)); }
        }
        foreach (var profile in selected)
        {
            if (!deleteCaches.TryGetValue(profile, out var removeCache)) continue;
            var label = Label(profile);
            try
            {
                if (profile.Equals(AppServices.ProfileName, StringComparison.OrdinalIgnoreCase)) throw new InvalidOperationException("账户正在使用或文件不可访问，无法删除。");
                AppServices.Profiles.Delete(profile, removeCache);deleted++;
            }
            catch (Exception ex) { failures.Add(label + "：" + T(ex is IOException ? "账户正在使用或文件不可访问，无法删除。" : ex.Message)); }
        }
        RefreshProfiles();StatusText.Text = string.Format(T("已删除 {0} 个配置"), deleted);
        if (failures.Count > 0) await ShowError(string.Join("\n", failures));
    }
    private ContentDialog Dialog(string title, object content, string primary) => new() { XamlRoot = RootGrid.XamlRoot, Title = T(title), Content = content, PrimaryButtonText = T(primary), CloseButtonText = T("取消"), DefaultButton = ContentDialogButton.Primary, RequestedTheme = RootGrid.ActualTheme };
    private async Task ShowError(string message) => await new ContentDialog { XamlRoot = RootGrid.XamlRoot, Title = T("账户操作失败"), Content = T(message), CloseButtonText = T("关闭"), RequestedTheme = RootGrid.ActualTheme }.ShowAsync();
    private void RefreshButton_OnClick(object sender, RoutedEventArgs e) => RefreshProfiles();
    private void CloseButton_OnClick(object sender, RoutedEventArgs e) => Close();
    private void TitleDragRegion_OnPointerPressed(object sender, PointerRoutedEventArgs e)
    {
        if (!e.GetCurrentPoint(TitleDragRegion).Properties.IsLeftButtonPressed || !WindowInterop.TryGetCursorPosition(out var cursor) || !TitleDragRegion.CapturePointer(e.Pointer)) return;
        _dragPointerId = e.Pointer.PointerId;_dragStartCursor = cursor;_dragStartWindow = AppWindow.Position;e.Handled = true;
    }
    private void TitleDragRegion_OnPointerMoved(object sender, PointerRoutedEventArgs e)
    {
        if (_dragPointerId != e.Pointer.PointerId) return;
        if (!e.GetCurrentPoint(TitleDragRegion).Properties.IsLeftButtonPressed) { TitleDragRegion_OnPointerReleased(sender, e);return; }
        if (!WindowInterop.TryGetCursorPosition(out var cursor)) return;
        AppWindow.Move(new PointInt32(_dragStartWindow.X + cursor.X - _dragStartCursor.X, _dragStartWindow.Y + cursor.Y - _dragStartCursor.Y));e.Handled = true;
    }
    private void TitleDragRegion_OnPointerReleased(object sender, PointerRoutedEventArgs e) { if (_dragPointerId != e.Pointer.PointerId) return;_dragPointerId = null;TitleDragRegion.ReleasePointerCapture(e.Pointer); }
    private void TitleDragRegion_OnPointerCaptureLost(object sender, PointerRoutedEventArgs e) => _dragPointerId = null;
}
