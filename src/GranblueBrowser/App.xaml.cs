using GranblueBrowser.Services;
using Microsoft.UI.Xaml;

namespace GranblueBrowser;

public partial class App : Application
{
    private Window? _mainWindow;
    private WelcomeWindow? _welcomeWindow;

    public App()
    {
        AppServices.Log("App constructor entered.");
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
            await AppServices.InitializeAsync();
            AppServices.Log("App services initialized.");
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
        }
        catch (Exception ex)
        {
            AppServices.Log($"App.OnLaunched failed: {ex}");
            throw;
        }
    }
}
