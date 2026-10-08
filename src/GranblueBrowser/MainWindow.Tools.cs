using GranblueBrowser.Models;
using GranblueBrowser.Controls;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Media;
using Windows.ApplicationModel.DataTransfer;

namespace GranblueBrowser;

public sealed partial class MainWindow
{
    private const string ToolDragFormat = "Grancypher.ToolId";
    private readonly Dictionary<string, ButtonBase> _toolButtons = [];
    private readonly Dictionary<string, string> _toolNames = [];
    private bool _toolDraggingInitialized;
    private bool _navigationDraggingInitialized;
    private int _visibleNavigationCount = -1;

    private void RebuildToolButtons()
    {
        InitializeMemoTool();
        AppServices.Debug($"Toolbar refresh: extensions={string.Join(",", AppServices.Settings.Current.Extensions.Select(x => x.Name + ":" + x.IsLoaded + ":" + ExtensionService.IsEffective(x)))}");
        FunctionSection.Children.Clear();
        _toolButtons.Clear();
        _toolNames.Clear();
        foreach (var (id, name, button) in new (string, string, ButtonBase)[]
        {
            ("accounts", "账户切换与管理", AccountsButton), ("split", "切换双窗口", SplitButton),
            ("fit", "重新适配游戏画面", FitGameButton), ("top", "窗口置顶", AlwaysOnTopButton),
            ("new-window", "打开新窗口", NewWindowButton), ("memo", "备忘录", _memoButton), ("settings", "设置", SettingsButton)
        })
        {
            _toolButtons[id] = button;
            _toolNames[id] = name;
            if (!_toolDraggingInitialized) ConfigureToolDrag(button, id);
        }
        _toolDraggingInitialized = true;
        foreach (var entry in AppServices.Settings.Current.Extensions.Where(ExtensionService.IsEffective))
        {
            var id = "extension:" + entry.Id;
            var button = new Button
            {
                Style = (Style)Application.Current.Resources["SidebarButtonStyle"],
                Content = BookmarkVisuals.Create(new Bookmark { Title = entry.Name, IconSource = entry.IconPath }, 14)
            };
            ToolTipService.SetToolTip(button, $"{entry.Name} {entry.Version}");
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(button, entry.Name);
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetAutomationId(button, id);
            button.Click += async (_, _) => await OpenExtensionActionAsync(entry);
            button.RightTapped += (_, args) => ShowExtensionMenu(button, entry, args);
            ConfigureToolDrag(button, id);
            ScaleSidebarButton(button, 14);
            _toolButtons[id] = button;
            _toolNames[id] = entry.Name;
            if (_extensionVisualStates.TryGetValue(entry.Id, out var state)) _ = ApplyExtensionVisualAsync(entry, state);
        }
        var order = AppServices.Settings.Current.ToolOrder;
        // Keep the familiar default positions on first use; new extensions are
        // added before Settings and the immovable More button.
        foreach (var id in new[] { "accounts", "split", "fit", "top", "new-window", "memo" }
                     .Concat(_toolButtons.Keys.Where(x => x.StartsWith("extension:"))).Append("settings"))
            if (!order.Contains(id))
            {
                var settingsIndex = order.IndexOf("settings");
                if (id == "new-window" && order.IndexOf("top") is var topIndex && topIndex >= 0) order.Insert(topIndex + 1, id);
                else if ((id == "memo" || id.StartsWith("extension:")) && settingsIndex >= 0) order.Insert(settingsIndex, id);
                else order.Add(id);
            }
        foreach (var id in order.Where(_toolButtons.ContainsKey)) FunctionSection.Children.Add(_toolButtons[id]);
        FunctionSection.Children.Add(MoreButton);
        if (!_navigationDraggingInitialized)
        {
            foreach (var (id, _, button, _) in NavigationButtons()) ConfigureToolDrag(button, id, navigation: true);
            _navigationDraggingInitialized = true;
        }
        RefreshFunctionButtons();
    }

    private bool ToolPinned(string id)
    {
        var settings = AppServices.Settings.Current;
        return id.StartsWith("extension:")
            ? settings.Extensions.FirstOrDefault(x => "extension:" + x.Id == id)?.PinnedToToolbar == true
            : !settings.HiddenTools.Contains(id);
    }

    private void LayoutToolButtons()
    {
        LayoutNavigationButtons();
        var capacity = FunctionSectionHost.ActualHeight <= 0
            ? int.MaxValue : Math.Max(1, (int)Math.Floor((FunctionSectionHost.ActualHeight - 3 * SidebarScale) / (25 * SidebarScale)));
        var remaining = capacity - 1;
        foreach (var id in AppServices.Settings.Current.ToolOrder.Where(_toolButtons.ContainsKey))
        {
            var visible = ToolPinned(id) && remaining > 0;
            _toolButtons[id].Visibility = visible ? Visibility.Visible : Visibility.Collapsed;
            if (visible) remaining--;
        }
        MoreButton.Visibility = Visibility.Visible;
    }

    private IEnumerable<(string Id, string Name, Button Button, SidebarIconKind Icon)> NavigationButtons()
    {
        var items = new (string Id, string Name, Button Button, SidebarIconKind Icon)[]
        {
            ("navigation:quick-access", "速达", QuickAccessButton, SidebarIconKind.QuickAccess),
            ("navigation:back", "返回上一页", BackButton, SidebarIconKind.Back),
            ("navigation:reload", "刷新页面", ReloadButton, SidebarIconKind.Reload),
            ("navigation:home", "打开主页", HomeButton, SidebarIconKind.Home)
        };
        foreach (var id in AppServices.Settings.Current.NavigationOrder.Concat(items.Select(item => item.Id)).Distinct())
            if (items.FirstOrDefault(item => item.Id == id) is var item && item.Button is not null) yield return item;
    }

    private void LayoutNavigationButtons()
    {
        var visibleCount = 0;
        var buttons = NavigationButtons().ToArray();
        var orderedChildren = buttons.Select(item => (UIElement)item.Button).Append(StatusText).ToArray();
        if (!SystemSection.Children.SequenceEqual(orderedChildren))
        {
            SystemSection.Children.Clear();
            foreach (var child in orderedChildren) SystemSection.Children.Add(child);
        }
        foreach (var (id, _, button, _) in buttons)
        {
            var show = !AppServices.Settings.Current.HiddenTools.Contains(id);
            button.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
            if (show) visibleCount++;
        }
        SystemSection.Visibility = visibleCount > 0 ? Visibility.Visible : Visibility.Collapsed;
        if (_visibleNavigationCount != visibleCount) { _visibleNavigationCount = visibleCount; ApplyBookmarkSectionLayout(); }
    }

    private void ConfigureToolDrag(ButtonBase button, string id, bool navigation = false)
    {
        var format = navigation ? "Grancypher.NavigationId" : ToolDragFormat;
        bool Allowed() => !AppServices.Settings.Current.SidebarLayoutLocked;
        bool Valid(string value) => navigation ? SidebarLayoutPolicy.NavigationIds.Contains(value) : _toolButtons.ContainsKey(value);
        List<string> Order() => navigation ? AppServices.Settings.Current.NavigationOrder : AppServices.Settings.Current.ToolOrder;
        bool After(double y) => SidebarLayoutPolicy.InsertAfter(navigation
            ? NavigationButtons().FirstOrDefault(item => item.Button.Visibility == Visibility.Visible).Id == id
            : Order().FirstOrDefault(value => _toolButtons.TryGetValue(value, out var entry) && entry.Visibility == Visibility.Visible) == id, y, button.ActualHeight);
        button.CanDrag = button.AllowDrop = Allowed();
        ButtonDragStarter.Attach(button, ex =>
        {
            AppServices.Log($"Toolbar drag failed: {ex}");
            StatusText.Text = ex.Message;
        });
        button.DragStarting += (_, args) =>
        {
            if (!Allowed()) { args.Cancel = true; return; }
            args.Data.SetData(format, id);
            args.Data.RequestedOperation = DataPackageOperation.Move;
        };
        button.DragOver += (_, args) =>
        {
            if (!Allowed() || !args.DataView.Contains(format)) return;
            args.Handled = true;
            args.AcceptedOperation = DataPackageOperation.Move;
            var after = After(args.GetPosition(button).Y);
            button.BorderBrush = (Brush)Application.Current.Resources["GranblueAccentBrush"];
            button.BorderThickness = after ? new Thickness(0, 0, 0, 2) : new Thickness(0, 2, 0, 0);
            args.DragUIOverride.IsCaptionVisible = args.DragUIOverride.IsGlyphVisible = false;
        };
        button.DragLeave += (_, _) => button.BorderThickness = new Thickness(0);
        button.Drop += async (_, args) =>
        {
            if (!Allowed() || !args.DataView.Contains(format)) return;
            var after = After(args.GetPosition(button).Y);
            var deferral = args.GetDeferral();
            args.Handled = true;
            try
            {
                var source = await args.DataView.GetDataAsync(format) as string;
                var order = Order();
                if (source is null || source == id || !Valid(source) || !Allowed()) return;
                order.Remove(source);
                order.Insert(order.IndexOf(id) + (after ? 1 : 0), source);
                await AppServices.Settings.SaveAsync();
                RebuildToolButtons();
            }
            catch (Exception ex) { StatusText.Text = ex.Message; }
            finally { button.BorderThickness = new Thickness(0); deferral.Complete(); }
        };
    }

    private async Task ShowToolManagerAsync()
    {
        var items = new List<IconManagerItem>();
        foreach (var (id, name, _, icon) in NavigationButtons())
            items.Add(new(id, name, "导航区", ColorfulIcons.Create(icon, 22), ToolPinned(id)));
        foreach (var id in AppServices.Settings.Current.ToolOrder.Where(_toolButtons.ContainsKey))
        {
            UIElement icon;
            if (id.StartsWith("extension:"))
            {
                var entry = AppServices.Settings.Current.Extensions.First(x => "extension:" + x.Id == id);
                icon = BookmarkVisuals.Create(new Bookmark { Title = entry.Name, IconSource = entry.IconPath }, 22);
            }
            else icon = ColorfulIcons.Create(id switch
            {
                "accounts" => SidebarIconKind.Accounts, "split" => SidebarIconKind.Split,
                "fit" => SidebarIconKind.Fit, "top" => SidebarIconKind.Pin, "new-window" => SidebarIconKind.NewWindow,
                "memo" => SidebarIconKind.Memo, _ => SidebarIconKind.Settings
            }, 22);
            items.Add(new(id, _toolNames[id], id.StartsWith("extension:") ? "插件" : "工具区", icon, ToolPinned(id)));
        }
        var panel = new IconManagerPanel(items, AppServices.Settings.Current.Language,
            Math.Clamp(RootGrid.ActualHeight - 220, 220, 560), RootGrid.ActualWidth);
        var dialog = new ContentDialog
        {
            XamlRoot = RootGrid.XamlRoot, Title = "图标管理", PrimaryButtonText = "保存", CloseButtonText = "取消",
            DefaultButton = ContentDialogButton.Primary,
            Content = panel, RequestedTheme = RootGrid.ActualTheme
        };
        LocalizationService.Apply(dialog, AppServices.Settings.Current.Language);
        if (await ShowBrowserDialogAsync(dialog) != ContentDialogResult.Primary) return;
        var settings = AppServices.Settings.Current;
        foreach (var (id, choice) in panel.Choices)
        {
            if (id.StartsWith("extension:"))
            {
                var entry = settings.Extensions.FirstOrDefault(x => "extension:" + x.Id == id);
                if (entry is not null) entry.PinnedToToolbar = choice.IsOn;
            }
            else if (choice.IsOn) settings.HiddenTools.Remove(id);
            else if (!settings.HiddenTools.Contains(id)) settings.HiddenTools.Add(id);
        }
        await AppServices.Settings.SaveAsync();
        AppServices.Extensions.NotifyChanged();
        LayoutToolButtons();
    }

    private IEnumerable<MenuFlyoutItemBase> HiddenToolActions()
    {
        foreach (var id in AppServices.Settings.Current.ToolOrder.Where(_toolButtons.ContainsKey))
        {
            if (!ToolPinned(id) || _toolButtons[id].Visibility == Visibility.Visible) continue;
            if (id is "top" or "split")
            {
                var toggle = new ToggleMenuFlyoutItem { Text = _toolNames[id], IsChecked = ((ToggleButton)_toolButtons[id]).IsChecked == true };
                toggle.Click += (_, _) =>
                {
                    ((ToggleButton)_toolButtons[id]).IsChecked = toggle.IsChecked;
                    if (id == "top") AlwaysOnTopButton_OnClick(AlwaysOnTopButton, new RoutedEventArgs());
                    else SplitButton_OnClick(SplitButton, new RoutedEventArgs());
                };
                yield return toggle;
            }
            else
            {
                var item = new MenuFlyoutItem { Text = _toolNames[id] };
                item.Click += async (_, _) =>
                {
                    if (id == "accounts") DispatcherQueue.TryEnqueue(() => AccountsFlyout.ShowAt(MoreButton));
                    else if (id == "fit") FitGameButton_OnClick(FitGameButton, new RoutedEventArgs());
                    else if (id == "settings") SettingsButton_OnClick(SettingsButton, new RoutedEventArgs());
                    else if (id == "new-window") NewWindowButton_OnClick(NewWindowButton, new RoutedEventArgs());
                    else if (id == "memo") OpenMemo();
                    else if (AppServices.Settings.Current.Extensions.FirstOrDefault(x => "extension:" + x.Id == id) is { } entry)
                        await OpenExtensionActionAsync(entry);
                };
                yield return item;
            }
        }
    }
}
