using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.Windows.Storage.Pickers;

namespace GranblueBrowser;

public sealed partial class SettingsWindow
{
    private bool _changingChromeExtensions;

    private void InitializeChromeExtensions()
    {
        ChromeExtensionsEnabledBox.IsOn = _settings.ChromeExtensionsEnabled;
        ChromeExtensionsEnabledBox.Toggled += async (_, _) =>
        {
            if (_changingChromeExtensions) return;
            await ExtensionOperationAsync(async () =>
            {
                _settings.ChromeExtensionsEnabled = ChromeExtensionsEnabledBox.IsOn;
                await AppServices.Settings.SaveAsync();
                await AppServices.Extensions.ApplyExperimentalStateAsync(_getExtensionProfile());
            });
        };
        RefreshChromeExtensions();
    }

    public void ShowExperimentalFeatures()
    {
        Activate();
        RootGrid.DispatcherQueue.TryEnqueue(() => ExperimentalGroup.StartBringIntoView());
    }

    private async Task ExtensionOperationAsync(Func<Task> action)
    {
        if (_changingChromeExtensions) return;
        _changingChromeExtensions = true;
        ChromeExtensionsEnabledBox.IsEnabled = AddChromeExtensionButton.IsEnabled = false;
        ChromeExtensionsPanel.IsHitTestVisible = false;
        try
        {
            await action();
            LocalizationService.SetText(ChromeExtensionStatus, "插件设置已生效。已打开的网页请刷新后验证。", _settings.Language);
        }
        catch (Exception ex)
        {
            ChromeExtensionStatus.Text = string.Format(T("插件操作失败：{0}"), ex.Message);
            AppServices.Log($"Extension operation failed: {ex}");
        }
        finally
        {
            ChromeExtensionsEnabledBox.IsOn = _settings.ChromeExtensionsEnabled;
            _changingChromeExtensions = false;
            ChromeExtensionsEnabledBox.IsEnabled = ChromeExtensionsPanel.IsHitTestVisible = true;
            RefreshChromeExtensions();
            AppServices.Extensions.NotifyChanged();
        }
    }

    private async void AddChromeExtensionButton_OnClick(object sender, RoutedEventArgs e)
    {
        if (_changingChromeExtensions || !_settings.ChromeExtensionsEnabled) return;
        var picker = new FolderPicker(AppWindow.Id);
        var folder = await picker.PickSingleFolderAsync();
        if (folder is null) return;
        try
        {
            var entry = new BrowserExtensionEntry { FolderPath = folder.Path, PinnedToToolbar = false };
            ExtensionService.ReadManifest(entry);
            if (ExtensionService.IsTarou(entry)) throw new InvalidOperationException("太郎请在设置中的“太郎”页面添加。");
            if (!await EditExtensionPermissionsAsync(entry, adding: true)) return;
            await ExtensionOperationAsync(async () => await AppServices.Extensions.AddAsync(_getExtensionProfile(), folder.Path, entry));
        }
        catch (Exception ex) { ChromeExtensionStatus.Text = string.Format(T("添加失败：{0}"), ex.Message); }
    }

    private void RefreshChromeExtensions()
    {
        if (ChromeExtensionsPanel is null) return;
        AddChromeExtensionButton.IsEnabled = _settings.ChromeExtensionsEnabled && !_changingChromeExtensions;
        ChromeExtensionsPanel.Children.Clear();
        var entries = _settings.Extensions.Where(x => !ExtensionService.IsTarou(x)).ToArray();
        if (entries.Length == 0)
            ChromeExtensionsPanel.Children.Add(new TextBlock { Text = T("尚未添加 Chrome 插件。"), FontSize = 11 });
        foreach (var entry in entries)
        {
            var panel = new StackPanel { Spacing = 6 };
            var header = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
            header.Children.Add(BookmarkVisuals.Create(new Bookmark { Title = entry.Name, IconSource = entry.IconPath }, 24));
            header.Children.Add(new TextBlock { Text = $"{entry.Name} · {entry.Version}", Tag = "user-content", FontSize = 13,
                VerticalAlignment = VerticalAlignment.Center, TextWrapping = TextWrapping.Wrap });
            panel.Children.Add(header);
            panel.Children.Add(new TextBlock { Text = entry.FolderPath, Tag = "user-content", FontSize = 11, TextWrapping = TextWrapping.Wrap });
            panel.Children.Add(new TextBlock { Text = string.IsNullOrEmpty(entry.LoadError)
                ? T(!_settings.ChromeExtensionsEnabled ? "实验功能已关闭" : entry.IsLoaded ? "已加载" : entry.Enabled ? "等待加载" : "已禁用")
                : T("加载失败：") + entry.LoadError, Tag = "user-content", FontSize = 11, TextWrapping = TextWrapping.Wrap });
            var switches = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 12 };
            var enabled = new CheckBox { Content = T("启用"), IsChecked = entry.Enabled, IsEnabled = _settings.ChromeExtensionsEnabled };
            enabled.Click += async (_, _) => await ExtensionOperationAsync(() => AppServices.Extensions.SetEnabledAsync(_getExtensionProfile(), entry, enabled.IsChecked == true));
            switches.Children.Add(enabled);
            var pinned = new CheckBox { Content = T("固定到工具区"), IsChecked = entry.PinnedToToolbar };
            pinned.Click += async (_, _) => await ExtensionOperationAsync(async () => { entry.PinnedToToolbar = pinned.IsChecked == true; await AppServices.Settings.SaveAsync(); });
            switches.Children.Add(pinned);
            panel.Children.Add(switches);
            var actions = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
            void Action(string label, Func<Task> handler, bool available = true)
            {
                var button = new Button { Content = T(label), IsEnabled = available };
                button.Click += async (_, _) => await handler();
                actions.Children.Add(button);
            }
            Action("详情与权限", async () =>
            {
                if (await EditExtensionPermissionsAsync(entry))
                    await ExtensionOperationAsync(async () =>
                    {
                        await AppServices.Settings.SaveAsync();
                        if (_settings.ChromeExtensionsEnabled && entry.Enabled) await AppServices.Extensions.ReloadAsync(_getExtensionProfile(), entry);
                    });
            });
            Action("重新加载", () => ExtensionOperationAsync(() => AppServices.Extensions.ReloadAsync(_getExtensionProfile(), entry)),
                _settings.ChromeExtensionsEnabled && entry.Enabled);
            Action("打开选项", () => ExtensionOperationAsync(() => OpenExtensionPageAsync(entry, entry.OptionsPage, false)),
                entry.IsLoaded && !string.IsNullOrEmpty(entry.OptionsPage));
            Action("移除", async () =>
            {
                var dialog = new ContentDialog { XamlRoot = RootGrid.XamlRoot, Title = T("移除插件？"),
                    Content = entry.Name, PrimaryButtonText = T("移除"), CloseButtonText = T("取消"), RequestedTheme = RootGrid.ActualTheme };
                if (await dialog.ShowAsync() == ContentDialogResult.Primary)
                    await ExtensionOperationAsync(() => AppServices.Extensions.RemoveAsync(_getExtensionProfile(), entry));
            });
            panel.Children.Add(actions);
            ChromeExtensionsPanel.Children.Add(new Border { Child = panel, Padding = new Thickness(10), CornerRadius = new CornerRadius(5),
                BorderThickness = new Thickness(1), BorderBrush = (Brush)Application.Current.Resources["HairlineBrush"] });
        }
    }

    private async Task<bool> EditExtensionPermissionsAsync(BrowserExtensionEntry entry, bool adding = false)
    {
        try { ExtensionService.ReadManifest(entry); }
        catch (Exception ex) { ChromeExtensionStatus.Text = string.Format(T("读取失败：{0}"), ex.Message); return false; }
        var panel = new StackPanel { Spacing = 10 };
        panel.Children.Add(new TextBlock { Text = $"{entry.Name} · {entry.Version}", Tag = "user-content", FontSize = 14 });
        panel.Children.Add(new TextBlock { Text = "插件要求的权限", FontSize = 12 });
        panel.Children.Add(new TextBlock { Text = entry.Permissions.Count == 0 ? T("无") : string.Join("、", entry.Permissions),
            Tag = "user-content", FontSize = 11, TextWrapping = TextWrapping.Wrap });
        panel.Children.Add(new TextBlock { Text = "插件声明的网站范围", FontSize = 12 });
        panel.Children.Add(new TextBlock { Text = entry.RequestedSites.Count == 0 ? T("无") : string.Join("\n", entry.RequestedSites),
            Tag = "user-content", FontSize = 11, TextWrapping = TextWrapping.Wrap });
        var access = new ComboBox { Header = "有权访问的网站", HorizontalAlignment = HorizontalAlignment.Stretch };
        foreach (var label in new[] { "插件声明的网站", "仅指定的网站", "不允许访问网站" }) access.Items.Add(new ComboBoxItem { Content = label });
        access.SelectedIndex = (int)entry.SiteAccess;
        panel.Children.Add(access);
        var sites = new TextBox { Header = "允许的网站（每行一个网址）", Text = string.Join("\n", entry.AllowedSites), AcceptsReturn = true,
            TextWrapping = TextWrapping.Wrap, MinHeight = 64, MaxHeight = 130, IsEnabled = access.SelectedIndex == 1,
            PlaceholderText = "https://game.granbluefantasy.jp/" };
        access.SelectionChanged += (_, _) => sites.IsEnabled = access.SelectedIndex == 1;
        panel.Children.Add(sites);
        var fileAccess = new CheckBox { Content = "允许访问文件网址", IsChecked = entry.AllowFileAccess,
            IsEnabled = access.SelectedIndex == 0 };
        access.SelectionChanged += (_, _) => fileAccess.IsEnabled = access.SelectedIndex == 0;
        panel.Children.Add(fileAccess);
        var userScripts = new ToggleSwitch { Header = "用户脚本兼容支持（实验）", OffContent = "关闭", OnContent = "开启",
            IsOn = entry.AllowUserScripts, IsEnabled = entry.Permissions.Concat(entry.OptionalPermissions).Contains("userScripts") };
        panel.Children.Add(userScripts);
        panel.Children.Add(new TextBlock { Text = "支持脚本注册、更新、卸载、独立脚本世界及后台消息通信。开启后插件可在获准网站执行用户脚本；兼容性仍需按插件验证。", TextWrapping = TextWrapping.Wrap, FontSize = 11 });
        var optional = new Dictionary<string, CheckBox>();
        if (entry.OptionalPermissions.Count > 0)
        {
            panel.Children.Add(new TextBlock { Text = "可选权限", FontSize = 12 });
            foreach (var permission in entry.OptionalPermissions.Where(x => x != "userScripts"))
            {
                var box = new CheckBox { Content = T(PermissionLabel(permission)), IsChecked = entry.GrantedOptionalPermissions.Contains(permission) };
                optional[permission] = box;
                panel.Children.Add(box);
            }
        }
        var pinned = new CheckBox { Content = "固定到工具区", IsChecked = entry.PinnedToToolbar };
        panel.Children.Add(pinned);
        var error = new TextBlock { TextWrapping = TextWrapping.Wrap, FontSize = 11 };
        panel.Children.Add(error);
        var dialog = new ContentDialog { XamlRoot = RootGrid.XamlRoot, Title = adding ? "添加 Chrome 插件" : "插件详情与权限",
            PrimaryButtonText = adding ? "添加" : "保存", CloseButtonText = "取消", RequestedTheme = RootGrid.ActualTheme,
            Content = new ScrollViewer { Content = panel, MaxHeight = 470, VerticalScrollBarVisibility = ScrollBarVisibility.Auto } };
        List<string> normalized = [];
        dialog.PrimaryButtonClick += (_, args) =>
        {
            try
            {
                normalized = access.SelectedIndex == 1
                    ? sites.Text.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
                        .Select(ExtensionManifestPolicy.NormalizeSite).Distinct().ToList() : entry.AllowedSites;
                if (access.SelectedIndex == 1 && normalized.Count == 0) throw new ArgumentException("请至少输入一个允许访问的网站。");
            }
            catch (Exception ex) { error.Text = T(ex.Message); args.Cancel = true; }
        };
        LocalizationService.Apply(dialog, _settings.Language);
        if (await dialog.ShowAsync() != ContentDialogResult.Primary) return false;
        entry.SiteAccess = (ExtensionSiteAccess)access.SelectedIndex;
        entry.AllowedSites = normalized;
        entry.AllowFileAccess = fileAccess.IsChecked == true;
        entry.AllowUserScripts = userScripts.IsOn;
        entry.PinnedToToolbar = pinned.IsChecked == true;
        entry.GrantedOptionalPermissions = optional.Where(x => x.Value.IsChecked == true).Select(x => x.Key).ToList();
        if (entry.AllowUserScripts && entry.OptionalPermissions.Contains("userScripts")) entry.GrantedOptionalPermissions.Add("userScripts");
        return true;
    }

    private static Task OpenExtensionPageAsync(BrowserExtensionEntry entry, string relative, bool compact)
    {
        if (!entry.IsLoaded || string.IsNullOrEmpty(entry.ExtensionId)) throw new InvalidOperationException("插件尚未加载。");
        var root = new Uri($"chrome-extension://{entry.ExtensionId}/");
        var page = new Uri(root, relative);
        if (page.Scheme != root.Scheme || page.Host != root.Host) throw new InvalidOperationException("插件页面地址无效。");
        return BrowserPopupService.OpenUrlAsync(page.AbsoluteUri, "Grancypher · " + entry.Name, compact);
    }

    private static string PermissionLabel(string permission) => permission switch
    {
        "downloads" => "下载权限",
        "notifications" => "通知权限",
        "clipboardWrite" => "剪贴板写入权限",
        "clipboardRead" => "剪贴板读取权限",
        "tabs" => "标签页访问权限",
        "cookies" => "Cookie 访问权限",
        "storage" => "数据存储权限",
        "contextMenus" => "右键菜单权限",
        "webRequest" => "网络请求访问权限",
        _ => permission
    };
}
