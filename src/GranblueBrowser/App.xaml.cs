using GranblueBrowser.Services;
using System.Diagnostics;
using Microsoft.UI.Xaml;

namespace GranblueBrowser;

public partial class App : Application
{
    public void CloseForUpdate()
    {
        _mainWindow?.Close();
        Exit();
    }
    private Window? _mainWindow;
    private WelcomeWindow? _welcomeWindow;
    private Window? _migrationWindow;
    private readonly System.Threading.Timer _debugHeartbeat;

    public App()
    {
        AppServices.Log("App constructor entered.");
        AppServices.Debug($"Session started; OS={Environment.OSVersion}; runtime={Environment.Version}; profile={AppServices.ProfileName}.");
        _debugHeartbeat = new(_ =>
        {
            try
            {
                if (!AppServices.DebugEnabled) return;
                using var process = Process.GetCurrentProcess();
                AppServices.Debug($"Heartbeat; memory={process.WorkingSet64} bytes; threads={process.Threads.Count}.");
            }
            catch { }
        }, null, TimeSpan.FromMinutes(1), TimeSpan.FromMinutes(1));
        AppDomain.CurrentDomain.ProcessExit += (_, _) =>
        {
            try { AppServices.ResourceCache.FlushAsync().GetAwaiter().GetResult(); }
            catch (Exception ex) { AppServices.Debug($"Final cache statistics flush failed: {ex.Message}"); }
            AppServices.Log("Process exiting.");
            _debugHeartbeat.Dispose();
        };
        try
        {
            InitializeComponent();
            AppServices.Log("App.InitializeComponent completed.");
        }
        catch (Exception ex)
        {
            AppServices.Log($"App.InitializeComponent failed: {ex}");
            throw;
        }

        UnhandledException += (_, args) =>
        {
            AppServices.Log($"Unhandled exception: {args.Exception}");
        };
    }

    protected override async void OnLaunched(LaunchActivatedEventArgs args)
    {
        AppServices.Log("App.OnLaunched entered.");
        try
        {
            var commandLine = Environment.GetCommandLineArgs();
            if (AppServices.ProfileSelectionError is { } profileError)
            {
                await ShowProfileSelectionErrorAsync(profileError);
                return;
            }
            if (commandLine.Contains("--migrate-data", StringComparer.OrdinalIgnoreCase))
            {
                await RunMigrationAsync(commandLine);
                return;
            }
            var waitIndex = Array.FindIndex(commandLine, item => item.Equals("--wait-for-pid", StringComparison.OrdinalIgnoreCase));
            if (waitIndex >= 0 && waitIndex + 1 < commandLine.Length &&
                int.TryParse(commandLine[waitIndex + 1], out var previousPid))
            {
                try { using var previous = Process.GetProcessById(previousPid); await previous.WaitForExitAsync().WaitAsync(TimeSpan.FromMinutes(2)); }
                catch (ArgumentException) { }
            }
            await AppServices.InitializeAsync();
            AppServices.Log("App services initialized.");
            if (commandLine.Contains("--cache-smoke-test", StringComparer.OrdinalIgnoreCase))
            {
                await RunCacheSmokeTestAsync();
                return;
            }
            if (AppServices.IsFirstRun)
            {
                _welcomeWindow = new WelcomeWindow();
                _welcomeWindow.Completed += () =>
                {
                    _mainWindow = new MainWindow();
                    _mainWindow.Activate();
                    return Task.CompletedTask;
                };
                _welcomeWindow.Activate();
                AppServices.Log("First-run welcome window activated.");
                return;
            }
            _mainWindow = new MainWindow();
            AppServices.Log("MainWindow constructed.");
            _mainWindow.Activate();
            AppServices.Log("MainWindow activated.");
            if (AppServices.CacheCopyCompleted || AppServices.ProfileRelocationCompleted)
            {
                var dialog = new Microsoft.UI.Xaml.Controls.ContentDialog
                {
                    XamlRoot = _mainWindow.Content.XamlRoot,
                    Title = AppServices.CacheCopyCompleted && AppServices.ProfileRelocationCompleted
                        ? "资料迁移完成" : AppServices.CacheCopyCompleted ? "缓存复制完成" : "配置目录迁移完成",
                    Content = AppServices.CacheCopyCompleted && AppServices.ProfileRelocationCompleted
                        ? "用户配置、Cookies 和缓存已复制到新目录。"
                        : AppServices.CacheCopyCompleted
                            ? "原有缓存已复制到新的缓存目录，程序已使用新目录。"
                            : "用户配置和 Cookies 已复制到新目录，程序已使用新配置目录。",
                    CloseButtonText = "确定"
                };
                LocalizationService.Apply(dialog, AppServices.Settings.Current.Language);
                await dialog.ShowAsync();
            }
        }
        catch (Exception ex)
        {
            AppServices.Log($"App.OnLaunched failed: {ex}");
            throw;
        }
    }

    private async Task ShowProfileSelectionErrorAsync(string message)
    {
        var language = AppServices.Settings.Current.Language;
        var root = new Microsoft.UI.Xaml.Controls.Grid
        {
            Background = (Microsoft.UI.Xaml.Media.Brush)Resources["AppSurfaceBrush"]
        };
        var window = new Window { Title = LocalizationService.Translate("无法启动用户配置", language), Content = root };
        var loaded = new TaskCompletionSource();
        root.Loaded += (_, _) => loaded.TrySetResult();
        window.AppWindow.Resize(new Windows.Graphics.SizeInt32(540, 280));
        AppearanceService.Apply(AppServices.Settings.Current, root);
        window.Activate();
        await loaded.Task;
        try
        {
            await new Microsoft.UI.Xaml.Controls.ContentDialog
            {
                XamlRoot = root.XamlRoot, Title = LocalizationService.Translate("无法启动用户配置", language),
                Content = LocalizationService.Translate(message, language),
                CloseButtonText = LocalizationService.Translate("关闭", language), RequestedTheme = root.ActualTheme
            }.ShowAsync();
        }
        finally { window.Close(); Exit(); }
    }

    private async Task RunMigrationAsync(string[] commandLine)
    {
        var migrationSettings = new SettingsService(AppServices.ConfigurationDirectory);
        await migrationSettings.LoadAsync();
        var language = migrationSettings.Current.Language;
        string T(string source) => LocalizationService.Translate(source, language);
        var progressText = new Microsoft.UI.Xaml.Controls.TextBlock
        {
            Text = T("正在等待浏览器退出…"), TextWrapping = TextWrapping.Wrap, FontSize = 16
        };
        var progressBar = new Microsoft.UI.Xaml.Controls.ProgressBar
        {
            IsIndeterminate = true, Minimum = 0, Maximum = 100
        };
        var panel = new Microsoft.UI.Xaml.Controls.StackPanel { Spacing = 18, Padding = new Thickness(24) };
        panel.Children.Add(progressText);
        panel.Children.Add(progressBar);
        var root = new Microsoft.UI.Xaml.Controls.Grid();
        var scroll = new Microsoft.UI.Xaml.Controls.ScrollViewer
        {
            Content = panel,
            HorizontalScrollBarVisibility = Microsoft.UI.Xaml.Controls.ScrollBarVisibility.Disabled,
            VerticalScrollBarVisibility = Microsoft.UI.Xaml.Controls.ScrollBarVisibility.Auto
        };
        root.Children.Add(scroll);
        _migrationWindow = new Window { Title = T("Grancypher · 资料迁移"), Content = root };
        _migrationWindow.AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "GranblueLogo.ico"));
        var scale = Interop.WindowInterop.GetDpiScale(WinRT.Interop.WindowNative.GetWindowHandle(_migrationWindow));
        _migrationWindow.AppWindow.Resize(new Windows.Graphics.SizeInt32((int)(640 * scale), (int)(480 * scale)));
        _migrationWindow.Activate();

        var waitIndex = Array.FindIndex(commandLine, item => item.Equals("--wait-for-pid", StringComparison.OrdinalIgnoreCase));
        while (true)
        {
            try
            {
                var profileMode = AppServices.Profiles.PendingRelocationMode(AppServices.ProfileName);
                if (waitIndex >= 0 && waitIndex + 1 < commandLine.Length &&
                    int.TryParse(commandLine[waitIndex + 1], out var previousPid))
                {
                    try { using var previous = Process.GetProcessById(previousPid); await previous.WaitForExitAsync().WaitAsync(TimeSpan.FromMinutes(2)); }
                    catch (ArgumentException) { }
                }
                progressText.Text = T("正在迁移用户配置与缓存…");
                var result = await Task.Run(() =>
                {
                    var movedProfile = AppServices.Profiles.TryCompletePendingRelocation(AppServices.ProfileName, (done, total) =>
                    {
                        if (done < total && done % 16 != 0) return;
                        _migrationWindow.DispatcherQueue.TryEnqueue(() =>
                        {
                            progressBar.IsIndeterminate = total == 0;
                            if (total > 0) progressBar.Value = done * 100.0 / total;
                            progressText.Text = string.Format(T("正在复制用户配置与 Cookies：{0} / {1} 个文件"), done, total);
                        });
                    });
                    var copiedCache = AppServices.Profiles.TryCompletePendingCacheCopy(AppServices.ProfileName, (done, total) =>
                    {
                        if (done < total && done % 16 != 0) return;
                        _migrationWindow.DispatcherQueue.TryEnqueue(() =>
                        {
                            progressBar.IsIndeterminate = total == 0;
                            if (total > 0) progressBar.Value = done * 100.0 / total;
                            progressText.Text = string.Format(T("正在复制缓存：{0} / {1} 个文件"), done, total);
                        });
                    });
                    return (movedProfile, copiedCache);
                });
                progressBar.IsIndeterminate = false;
                progressBar.Value = 100;
                progressText.Text = T("资料迁移完成。");
                var completed = new Microsoft.UI.Xaml.Controls.ContentDialog
                {
                    XamlRoot = root.XamlRoot,
                    Title = T("迁移完成，需要重新启动"),
                    Content = T(result.movedProfile && result.copiedCache
                        ? "用户配置目录处理和缓存迁移已完成。点击确定后重新启动程序。"
                        : result.copiedCache
                            ? "原有缓存已复制到新的缓存目录。点击确定后重新启动程序。"
                            : profileMode == ProfileRelocationMode.Existing
                                ? "已切换到所选目录的用户配置和 Cookies。点击确定后重新启动程序。"
                                : profileMode == ProfileRelocationMode.New
                                    ? "已在所选目录新建用户配置。点击确定后重新启动程序。"
                                    : "用户配置和 Cookies 已复制到新目录。点击确定后重新启动程序。"),
                    PrimaryButtonText = T("确定"),
                    CloseButtonText = T("暂不重启")
                };
                LocalizationService.Apply(completed, language);
                if (await completed.ShowAsync() == Microsoft.UI.Xaml.Controls.ContentDialogResult.Primary)
                {
                    var launch = new ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, "Grancypher.exe")) { UseShellExecute = true };
                    launch.ArgumentList.Add("--profile");
                    launch.ArgumentList.Add(AppServices.ProfileName);
                    Process.Start(launch);
                }
                Exit();
                return;
            }
            catch (Exception ex)
            {
                progressText.Text = string.Format(T("迁移未完成：{0}"), T(ex.Message));
                AppServices.Log($"Migration failed: {ex}");
                var error = new Microsoft.UI.Xaml.Controls.ContentDialog
                {
                    XamlRoot = root.XamlRoot,
                    Title = T("迁移未完成"),
                    Content = T(ex.Message),
                    PrimaryButtonText = T("重试"),
                    CloseButtonText = T("关闭")
                };
                LocalizationService.Apply(error, language);
                if (await error.ShowAsync() != Microsoft.UI.Xaml.Controls.ContentDialogResult.Primary)
                {
                    Exit();
                    return;
                }
            }
        }
    }
}
