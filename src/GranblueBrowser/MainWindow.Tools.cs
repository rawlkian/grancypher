using GranblueBrowser.Models;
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

    private void RebuildToolButtons()
    {
        AppServices.Debug($"Toolbar refresh: extensions={string.Join(",", AppServices.Settings.Current.Extensions.Select(x => x.Name + ":" + x.IsLoaded + ":" + ExtensionService.IsEffective(x)))}");
        FunctionSection.Children.Clear();
        _toolButtons.Clear();
        _toolNames.Clear();
        foreach (var (id, name, button) in new (string, string, ButtonBase)[]
        {
            ("accounts", "账户切换与管理", AccountsButton), ("split", "切换双窗口", SplitButton),
            ("fit", "重新适配游戏画面", FitGameButton), ("top", "窗口置顶", AlwaysOnTopButton),
            ("settings", "设置", SettingsButton)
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
        foreach (var id in new[] { "accounts", "split", "fit", "top" }
                     .Concat(_toolButtons.Keys.Where(x => x.StartsWith("extension:"))).Append("settings"))
            if (!order.Contains(id))
            {
                var settingsIndex = order.IndexOf("settings");
                if (id.StartsWith("extension:") && settingsIndex >= 0) order.Insert(settingsIndex, id);
                else order.Add(id);
            }
        foreach (var id in order.Where(_toolButtons.ContainsKey)) FunctionSection.Children.Add(_toolButtons[id]);
        FunctionSection.Children.Add(MoreButton);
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

    private void ConfigureToolDrag(ButtonBase button, string id)
    {
        button.CanDrag = true;
        button.AllowDrop = true;
        ButtonDragStarter.Attach(button, ex =>
        {
            AppServices.Log($"Toolbar drag failed: {ex}");
            StatusText.Text = ex.Message;
        });
        button.DragStarting += (_, args) =>
        {
            args.Data.SetData(ToolDragFormat, id);
            args.Data.RequestedOperation = DataPackageOperation.Move;
        };
        button.DragOver += (_, args) =>
        {
            if (!args.DataView.Contains(ToolDragFormat)) return;
            args.Handled = true;
            args.AcceptedOperation = DataPackageOperation.Move;
            var after = args.GetPosition(button).Y >= button.ActualHeight / 2;
            button.BorderBrush = (Brush)Application.Current.Resources["GranblueAccentBrush"];
            button.BorderThickness = after ? new Thickness(0, 0, 0, 2) : new Thickness(0, 2, 0, 0);
            args.DragUIOverride.Caption = LocalizationService.Translate(after ? "移到图标后" : "移到图标前", AppServices.Settings.Current.Language);
        };
        button.DragLeave += (_, _) => button.BorderThickness = new Thickness(0);
        button.Drop += async (_, args) =>
        {
            if (!args.DataView.Contains(ToolDragFormat)) return;
            var after = args.GetPosition(button).Y >= button.ActualHeight / 2;
            var deferral = args.GetDeferral();
            args.Handled = true;
            try
            {
                var source = await args.DataView.GetDataAsync(ToolDragFormat) as string;
                var order = AppServices.Settings.Current.ToolOrder;
                if (source is null || source == id || !_toolButtons.ContainsKey(source)) return;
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
        var panel = new StackPanel { Spacing = 8 };
        panel.Children.Add(new TextBlock { Text = "勾选的图标显示在工具区，其余收纳到更多菜单。可直接拖动工具区图标调整顺序。更多始终在最下方。", TextWrapping = TextWrapping.Wrap });
        var choices = new Dictionary<string, CheckBox>();
        foreach (var id in AppServices.Settings.Current.ToolOrder.Where(_toolButtons.ContainsKey))
        {
            var choice = new CheckBox { Content = _toolNames[id], IsChecked = ToolPinned(id) };
            choices[id] = choice;
            panel.Children.Add(choice);
        }
        var dialog = new ContentDialog
        {
            XamlRoot = RootGrid.XamlRoot, Title = "图标管理", PrimaryButtonText = "保存", CloseButtonText = "取消",
            Content = new ScrollViewer { Content = panel, MaxHeight = 460 }, RequestedTheme = RootGrid.ActualTheme
        };
        LocalizationService.Apply(dialog, AppServices.Settings.Current.Language);
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
        var settings = AppServices.Settings.Current;
        foreach (var (id, choice) in choices)
        {
            if (id.StartsWith("extension:"))
            {
                var entry = settings.Extensions.FirstOrDefault(x => "extension:" + x.Id == id);
                if (entry is not null) entry.PinnedToToolbar = choice.IsChecked == true;
            }
            else if (choice.IsChecked == true) settings.HiddenTools.Remove(id);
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
            if (_toolButtons[id].Visibility == Visibility.Visible) continue;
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
                    else if (AppServices.Settings.Current.Extensions.FirstOrDefault(x => "extension:" + x.Id == id) is { } entry)
                        await OpenExtensionActionAsync(entry);
                };
                yield return item;
            }
        }
    }
}
