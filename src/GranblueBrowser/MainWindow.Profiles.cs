using System.Diagnostics;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace GranblueBrowser;

public sealed partial class MainWindow
{
    private ProfileManagerWindow? _profileManagerWindow;

    private void OpenProfileManager()
    {
        if (_profileManagerWindow is not null) { _profileManagerWindow.Activate(); return; }
        _profileManagerWindow = new ProfileManagerWindow(AppWindow, LaunchProfile);
        _profileManagerWindow.Closed += (_, _) => _profileManagerWindow = null;
        _profileManagerWindow.Activate();
    }

    private async void NewWindowButton_OnClick(object sender, RoutedEventArgs e)
    {
        try { LaunchProfile(AppServices.ProfileName); }
        catch (Exception ex) { await ShowProfileErrorAsync(ex.Message); }
    }
    private string ProfileText(string source) => LocalizationService.Translate(source, AppServices.Settings.Current.Language);
    private string ProfileLabel(string name) => AppServices.Profiles.DisplayName(name) ??
        (name == ProfileService.DefaultProfile ? ProfileText("默认配置") : name);

    private void AccountsFlyout_OnOpening(object sender, object e)
    {
        AccountsFlyout.Items.Clear();
        try
        {
            AccountsFlyout.Items.Add(new MenuFlyoutItem
            {
                Text = string.Format(ProfileText("当前账户：{0}"), ProfileLabel(AppServices.ProfileName)), IsEnabled = false
            });
            AccountsFlyout.Items.Add(new MenuFlyoutSeparator());
            foreach (var name in AppServices.Profiles.List())
            {
                var profileMenu = new MenuFlyoutSubItem { Text = ProfileLabel(name) };
                var open = new MenuFlyoutItem { Text = ProfileText("启动此配置") };
                open.Click += async (_, _) =>
                {
                    try { LaunchProfile(name); }
                    catch (Exception ex) { await ShowProfileErrorAsync(ex.Message); }
                };
                profileMenu.Items.Add(open);
                var rename = new MenuFlyoutItem { Text = ProfileText("更改用户配置名…") };
                rename.Click += async (_, _) => await RenameProfileAsync(name);
                profileMenu.Items.Add(rename);
                var delete = new MenuFlyoutItem
                {
                    Text = ProfileText("删除账户配置…"),
                    IsEnabled = name != ProfileService.DefaultProfile &&
                        !name.Equals(AppServices.Profiles.StartupProfileName, StringComparison.OrdinalIgnoreCase) &&
                        !name.Equals(AppServices.ProfileName, StringComparison.OrdinalIgnoreCase) && !AppServices.Profiles.IsInUse(name)
                };
                delete.Click += async (_, _) => await DeleteProfileAsync(name);
                profileMenu.Items.Add(delete);
                AccountsFlyout.Items.Add(profileMenu);
            }
            AccountsFlyout.Items.Add(new MenuFlyoutSeparator());
            var manage = new MenuFlyoutItem { Text = ProfileText("用户配置管理…"), Icon = new SymbolIcon(Symbol.People) };
            manage.Click += (_, _) => OpenProfileManager();
            AccountsFlyout.Items.Add(manage);
            var create = new MenuFlyoutItem { Text = ProfileText("新建账户配置…") };
            create.Click += async (_, _) => await CreateProfileAsync();
            AccountsFlyout.Items.Add(create);
        }
        catch (Exception ex)
        {
            AccountsFlyout.Items.Add(new MenuFlyoutItem { Text = ProfileText("账户操作失败") + ": " + ex.Message, IsEnabled = false });
        }
    }

    private static void LaunchProfile(string name)
    {
        if (name != ProfileService.DefaultProfile && !File.Exists(AppServices.Profiles.SettingsPath(name)))
            throw new FileNotFoundException("账户配置不存在。");
        var launch = new ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, "Grancypher.exe"))
        {
            UseShellExecute = false, WorkingDirectory = AppContext.BaseDirectory
        };
        launch.ArgumentList.Add("--profile");
        launch.ArgumentList.Add(name);
        using var process = Process.Start(launch) ?? throw new InvalidOperationException("无法启动新的浏览器窗口。");
    }

    private async Task RenameProfileAsync(string profile)
    {
        var name = new TextBox { Header = ProfileText("用户配置名"), Text = ProfileLabel(profile), MaxLength = 48 };
        var error = new TextBlock { TextWrapping = TextWrapping.Wrap };
        var panel = new StackPanel { Spacing = 12 };
        panel.Children.Add(name);
        panel.Children.Add(new TextBlock
        {
            Text = ProfileText("配置名不能重复。改名不会改变资料目录、Cookies 或固定标识。使用 --profile 按名称启动时，请改用新配置名。"), TextWrapping = TextWrapping.Wrap
        });
        panel.Children.Add(error);
        var dialog = new ContentDialog
        {
            XamlRoot = RootGrid.XamlRoot, Title = ProfileText("更改用户配置名"), Content = panel,
            PrimaryButtonText = ProfileText("保存"), CloseButtonText = ProfileText("取消"),
            DefaultButton = ContentDialogButton.Primary, RequestedTheme = RootGrid.ActualTheme
        };
        dialog.PrimaryButtonClick += (_, args) =>
        {
            try { AppServices.Profiles.Rename(profile, name.Text); }
            catch (Exception ex) { error.Text = ProfileText(ex.Message); args.Cancel = true; }
        };
        await ShowBrowserDialogAsync(dialog);
    }

    private async Task CreateProfileAsync()
    {
        var name = new TextBox { Header = ProfileText("账户名称"), MaxLength = 48 };
        var error = new TextBlock { TextWrapping = TextWrapping.Wrap };
        var panel = new StackPanel { Spacing = 12 };
        panel.Children.Add(name);
        panel.Children.Add(new TextBlock { Text = ProfileText("新配置使用独立 Cookies，并默认共享缓存；不会复制当前账户的登录资料。"), TextWrapping = TextWrapping.Wrap });
        panel.Children.Add(error);
        var dialog = new ContentDialog
        {
            XamlRoot = RootGrid.XamlRoot, Title = ProfileText("新建账户配置"), Content = panel,
            PrimaryButtonText = ProfileText("新建"), CloseButtonText = ProfileText("取消"), DefaultButton = ContentDialogButton.Primary,
            RequestedTheme = RootGrid.ActualTheme
        };
        string? created = null;
        dialog.PrimaryButtonClick += (_, args) =>
        {
            try
            {
                created = AppServices.Profiles.CreateNamedProfile(name.Text, AppServices.Settings.Current.Language);
            }
            catch (Exception ex) { error.Text = ProfileText(ex.Message); args.Cancel = true; }
        };
        if (await ShowBrowserDialogAsync(dialog) != ContentDialogResult.Primary || created is null) return;
        try { LaunchProfile(created); }
        catch (Exception ex) { await ShowProfileErrorAsync(ex.Message); }
    }

    private async Task DeleteProfileAsync(string name)
    {
        var deleteCache = new CheckBox { Content = ProfileText("同时删除此账户独占的缓存文件夹"), IsChecked = false };
        var panel = new StackPanel { Spacing = 12 };
        panel.Children.Add(new TextBlock
        {
            Text = string.Format(ProfileText("将直接删除账户“{0}”的整个配置文件夹及 Cookies 资料，此操作不可撤销。"), ProfileLabel(name)),
            TextWrapping = TextWrapping.Wrap
        });
        panel.Children.Add(new TextBlock { Text = AppServices.Profiles.ProfileDirectory(name), TextWrapping = TextWrapping.Wrap, IsTextSelectionEnabled = true });
        try
        {
            panel.Children.Add(new TextBlock { Text = AppServices.Profiles.GetCookiesDirectory(name), TextWrapping = TextWrapping.Wrap, IsTextSelectionEnabled = true });
            if (AppServices.Profiles.IsCacheShared(name))
            {
                deleteCache.IsEnabled = false;
                panel.Children.Add(new TextBlock { Text = ProfileText("缓存与其他配置共用（已包含默认配置检查），将保留。"), TextWrapping = TextWrapping.Wrap });
            }
            else
            {
                panel.Children.Add(deleteCache);
                panel.Children.Add(new TextBlock { Text = AppServices.Profiles.GetCacheDirectory(name), TextWrapping = TextWrapping.Wrap, IsTextSelectionEnabled = true });
            }
        }
        catch (Exception ex)
        {
            await ShowProfileErrorAsync(ex.Message);
            return;
        }
        var dialog = new ContentDialog
        {
            XamlRoot = RootGrid.XamlRoot, Title = ProfileText("删除账户配置？"),
            Content = panel,
            PrimaryButtonText = ProfileText("确认删除"), CloseButtonText = ProfileText("取消"),
            DefaultButton = ContentDialogButton.Close, RequestedTheme = RootGrid.ActualTheme
        };
        if (await ShowBrowserDialogAsync(dialog) != ContentDialogResult.Primary) return;
        try { AppServices.Profiles.Delete(name, deleteCache.IsChecked == true); }
        catch (IOException) { await ShowProfileErrorAsync("账户正在使用或文件不可访问，无法删除。"); }
        catch (Exception ex) { await ShowProfileErrorAsync(ex.Message); }
    }

    private Task<ContentDialogResult> ShowProfileErrorAsync(string message) => ShowBrowserDialogAsync(new ContentDialog
    {
        XamlRoot = RootGrid.XamlRoot, Title = ProfileText("账户操作失败"), Content = ProfileText(message),
        CloseButtonText = ProfileText("关闭"), RequestedTheme = RootGrid.ActualTheme
    });
}
