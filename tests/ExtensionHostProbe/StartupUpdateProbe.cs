using System.IO.Compression;
using System.Net;
using System.Net.Sockets;
using System.Reflection;
using System.Security.Cryptography;
using System.Text.Json;
using System.Runtime.InteropServices.WindowsRuntime;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Automation.Peers;
using Microsoft.UI.Xaml.Automation.Provider;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Graphics.Imaging;
using Windows.Storage;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunStartupUpdateProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        { HomeUrl = "about:blank", CheckForUpdatesOnStartup = false, WindowWidth = 800, WindowHeight = 850 }));
        await AppServices.InitializeAsync();
        var settings = AppServices.Settings.Current;
        void Check(bool value, string message) { if (!value) throw new Exception(message); Console.WriteLine("PASS: " + message); }
        IEnumerable<DependencyObject> Nodes(DependencyObject node)
        {
            yield return node;
            for (var index = 0; index < VisualTreeHelper.GetChildrenCount(node); index++)
                foreach (var child in Nodes(VisualTreeHelper.GetChild(node, index))) yield return child;
        }
        ContentDialog? Dialog(FrameworkElement root) => root.XamlRoot is null ? null : VisualTreeHelper.GetOpenPopupsForXamlRoot(root.XamlRoot)
            .SelectMany(popup => Nodes(popup.Child)).OfType<ContentDialog>().FirstOrDefault();
        void Press(ContentDialog dialog, string name)
        {
            var button = Nodes(dialog).OfType<Button>().First(button => button.Name == name);
            var peer = FrameworkElementAutomationPeer.CreatePeerForElement(button);
            ((IInvokeProvider)peer.GetPattern(PatternInterface.Invoke)).Invoke();
        }
        Task Notify(AppRelease? release) => (Task)typeof(MainWindow).GetMethod("NotifyStartupUpdateAsync", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(_window, [release])!;
        async Task<Grid> NewWindow(AppLanguage language = AppLanguage.SimplifiedChinese, bool dark = false, bool compact = false)
        {
            var previous = _window;
            settings.CheckForUpdatesOnStartup = false; // Keep all network checks inside the fixture.
            settings.Language = language;
            settings.ColorMode = dark ? ColorMode.Dark : ColorMode.Light;
            settings.WindowWidth = compact ? 567 : 800;
            settings.WindowHeight = compact ? 740 : 850;
            _window = new MainWindow(); _window.AppWindow.Show(false);
            previous?.Close();
            var root = Field<Grid>(_window, "RootGrid");
            await Until(() => Task.FromResult(root.XamlRoot is not null && root.ActualHeight > 0));
            await Task.Delay(250);
            settings.CheckForUpdatesOnStartup = true;
            return root;
        }
        async Task Capture(ContentDialog dialog, string name)
        {
            await Task.Delay(200);
            var bitmap = new RenderTargetBitmap(); await bitmap.RenderAsync(dialog);
            var path = Path.Combine(AppServices.ConfigurationDirectory, name); File.WriteAllBytes(path, []);
            var file = await StorageFile.GetFileFromPathAsync(path);
            using var stream = await file.OpenAsync(FileAccessMode.ReadWrite);
            var encoder = await BitmapEncoder.CreateAsync(BitmapEncoder.PngEncoderId, stream);
            encoder.SetPixelData(BitmapPixelFormat.Bgra8, BitmapAlphaMode.Premultiplied,
                (uint)bitmap.PixelWidth, (uint)bitmap.PixelHeight, 96, 96, (await bitmap.GetPixelsAsync()).ToArray());
            await encoder.FlushAsync(); Console.WriteLine("IMAGE: " + path);
        }
        var nextVersion = new Version(UpdateService.CurrentVersion.Major, UpdateService.CurrentVersion.Minor, UpdateService.CurrentVersion.Build + 1);
        var release = new AppRelease(nextVersion, "https://github.com/rawlkian/grancypher-release/releases/tag/v" + nextVersion,
            "# Grancypher v0.4.2\n\n- 启动时发现更新后弹出新版提醒。\n- 展示当前版本、新版与更新内容。\n- 支持下载、校验和安装前确认。", new("fixture.zip", "http://127.0.0.1/unused", 1, new string('0', 64), false));
        var root = await NewWindow();
        settings.CheckForUpdatesOnStartup = false;
        await Notify(release);
        Check(Dialog(root) is null, "startup reminder stays off when the About switch is off");
        settings.CheckForUpdatesOnStartup = true;
        await Notify(null);
        Check(Dialog(root) is null, "no newer release produces no reminder");
        var pending = Notify(release);
        await Until(() => Task.FromResult(Dialog(root)?.Content is StartupUpdatePanel));
        var prompt = Dialog(root)!;
        var primaryView = (WebView2)Field<BrowserPane>(_window!, "PrimaryBrowser").FindName("GameView");
        Check(primaryView.Visibility == Visibility.Collapsed, "startup reminder hides the underlying browser surface");
        Check(Nodes(prompt).OfType<TextBlock>().Any(text => text.Text == nextVersion.ToString()) && prompt.SecondaryButtonText == "跳过此版本" && prompt.CloseButtonText == "我知道了",
            "reminder shows the new version and distinct skip/acknowledge actions");
        await Capture(prompt, "update-light.png");
        Press(prompt, "CloseButton"); await pending;
        Check(primaryView.Visibility == Visibility.Visible, "acknowledging the reminder restores the browser surface");
        Check(settings.CheckForUpdatesOnStartup && settings.SkippedStartupUpdateVersion == string.Empty && typeof(MainWindow).GetField("_aboutWindow", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(_window) is null,
            "Got it changes no update preference and starts no download");
        await Notify(release);
        Check(Dialog(root) is null, "a launch never repeats its dismissed reminder");
        foreach (var (language, dark, compact, image) in new[]
        {
            (AppLanguage.SimplifiedChinese, true, false, "update-dark.png"),
            (AppLanguage.English, false, true, "update-compact.png"),
            (AppLanguage.Japanese, false, true, "update-japanese.png")
        })
        {
            root = await NewWindow(language, dark, compact);
            pending = Notify(release);
            await Until(() => Task.FromResult(Dialog(root)?.Content is StartupUpdatePanel));
            prompt = Dialog(root)!;
            await Capture(prompt, image);
            var panel = (StartupUpdatePanel)prompt.Content;
            Check(panel.ActualHeight + 100 <= root.ActualHeight + 1 && panel.ActualWidth + 48 <= root.ActualWidth + 1,
                "localized reminder and actions fit: " + image);
            Press(prompt, "CloseButton"); await pending;
        }
        root = await NewWindow();
        pending = Notify(release);
        await Until(() => Task.FromResult(Dialog(root)?.Content is StartupUpdatePanel));
        Press(Dialog(root)!, "SecondaryButton"); await pending;
        var saved = new SettingsService(AppServices.ConfigurationDirectory);
        await saved.LoadAsync();
        Check(saved.Current.SkippedStartupUpdateVersion == nextVersion.ToString() && saved.Current.CheckForUpdatesOnStartup,
            "Skip version persists only the selected version while preserving startup checks");
        root = await NewWindow();
        await Notify(release with { Version = new Version(nextVersion.Major, nextVersion.Minor, nextVersion.Build, 0) });
        Check(Dialog(root) is null, "future launches suppress the skipped version, including equivalent version notation");
        typeof(MainWindow).GetMethod("AboutButton_OnClick", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(_window, [this, new RoutedEventArgs()]);
        var manualAbout = (AboutWindow)typeof(MainWindow).GetField("_aboutWindow", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(_window)!;
        Check(Field<Button>(manualAbout, "InstallUpdateButton").IsEnabled, "skipping leaves the cached release available for manual updating in About");
        manualAbout.Close();
        release = release with { Version = new Version(nextVersion.Major, nextVersion.Minor, nextVersion.Build + 1) };
        pending = Notify(release);
        await Until(() => Task.FromResult(Dialog(root)?.Content is StartupUpdatePanel));
        Check(settings.SkippedStartupUpdateVersion == nextVersion.ToString(), "a newer version prompts without clearing the saved skipped version");
        Press(Dialog(root)!, "CloseButton"); await pending;
        root = await NewWindow();
        var blocking = new ContentDialog { XamlRoot = root.XamlRoot, Content = "Fixture dialog", CloseButtonText = "Close" };
        var blockingTask = blocking.ShowAsync();
        await Until(() => Task.FromResult(Dialog(root) == blocking));
        pending = Notify(release);
        await Task.Delay(200);
        Check(Dialog(root) == blocking && !pending.IsCompleted, "startup reminder waits for an existing dialog");
        blocking.Hide(); await blockingTask;
        await Until(() => Task.FromResult(Dialog(root)?.Content is StartupUpdatePanel));
        var keepAlive = new Window { Content = new Grid() }; keepAlive.AppWindow.Show(false);
        _window!.Close(); await pending;
        Check(typeof(MainWindow).GetField("_aboutWindow", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(_window) is null,
            "closing the browser dismisses its reminder without updating");
        _window = null;

        using var payloadStream = new MemoryStream();
        using (var zip = new ZipArchive(payloadStream, ZipArchiveMode.Create, true))
        { using var writer = new StreamWriter(zip.CreateEntry("Grancypher.exe").Open()); writer.Write("Isolated fixture; never installed."); }
        var payload = payloadStream.ToArray();
        var portProbe = new TcpListener(IPAddress.Loopback, 0); portProbe.Start();
        var port = ((IPEndPoint)portProbe.LocalEndpoint).Port; portProbe.Stop();
        using var listener = new HttpListener(); listener.Prefixes.Add($"http://127.0.0.1:{port}/"); listener.Start();
        var serve = Task.Run(async () =>
        {
            var request = await listener.GetContextAsync().WaitAsync(TimeSpan.FromSeconds(20));
            request.Response.ContentLength64 = payload.Length;
            await request.Response.OutputStream.WriteAsync(payload); request.Response.Close();
        });
        root = await NewWindow();
        keepAlive.Close();
        release = release with { Asset = new("fixture.zip", $"http://127.0.0.1:{port}/package.zip", payload.Length, Convert.ToHexString(SHA256.HashData(payload)), false) };
        pending = Notify(release);
        await Until(() => Task.FromResult(Dialog(root)?.Content is StartupUpdatePanel));
        Press(Dialog(root)!, "PrimaryButton");
        AboutWindow? About() => (AboutWindow?)typeof(MainWindow).GetField("_aboutWindow", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(_window);
        await Until(() => Task.FromResult(About() is not null && Dialog(Field<Grid>(About()!, "RootGrid")) is { Title: "安装更新" }));
        await serve;
        var about = About()!;
        var package = (string)typeof(AboutWindow).GetField("_downloadedPackage", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(about)!;
        Check(File.Exists(package) && File.Exists(Path.Combine(Path.GetDirectoryName(package)!, "payload", "Grancypher.exe")),
            "Update enters the existing download, SHA-256 verification and extraction flow");
        Press(Dialog(Field<Grid>(about, "RootGrid"))!, "CloseButton");
        await pending;
        Check(settings.CheckForUpdatesOnStartup && Field<Button>(about, "InstallUpdateButton").IsEnabled,
            "installation waits for confirmation and postponing keeps the verified update available");
        about.Close();
        var directory = Path.GetFullPath(Path.GetDirectoryName(package)!);
        var expected = Path.GetFullPath(Path.Combine(Path.GetTempPath(), "Grancypher-Updates")) + Path.DirectorySeparatorChar;
        if (!directory.StartsWith(expected, StringComparison.OrdinalIgnoreCase)) throw new Exception("Unexpected fixture package directory");
        Directory.Delete(directory, true);
        Console.WriteLine("All startup update checks passed.");
    }
}
