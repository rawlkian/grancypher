using System.Runtime.InteropServices.WindowsRuntime;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Graphics.Imaging;
using Windows.Storage;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunDpiComparisonProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        {
            HomeUrl = "about:blank", CheckForUpdatesOnStartup = false, LocalCacheEnabled = false,
            ChromeExtensionsEnabled = false, ColorMode = ColorMode.Light, Language = AppLanguage.SimplifiedChinese
        }));
        await AppServices.InitializeAsync();
        _window = new MainWindow();
        _window.AppWindow.Show(false);
        foreach (var enabled in new[] { false, true })
        {
            AppServices.Settings.Current.HighDpiOptimizationEnabled = enabled;
            var manager = new BookmarkManagerWindow(AppServices.Settings.Current, _window.AppWindow,
                new Bookmark { Title = "示例书签", Url = "https://game.granbluefantasy.jp/" });
            try
            {
                manager.Activate();
                var root = Field<Grid>(manager, "_root");
                await Until(() => Task.FromResult(root.XamlRoot is not null && root.ActualWidth > 0));
                await Task.Delay(750);
                var bitmap = new RenderTargetBitmap();
                await bitmap.RenderAsync((FrameworkElement)manager.Content);
                var path = Path.Combine(AppServices.ConfigurationDirectory, enabled ? "dpi-on.png" : "dpi-off.png");
                File.WriteAllBytes(path, []);
                var file = await StorageFile.GetFileFromPathAsync(path);
                using var stream = await file.OpenAsync(FileAccessMode.ReadWrite);
                var encoder = await BitmapEncoder.CreateAsync(BitmapEncoder.PngEncoderId, stream);
                encoder.SetPixelData(BitmapPixelFormat.Bgra8, BitmapAlphaMode.Premultiplied,
                    (uint)bitmap.PixelWidth, (uint)bitmap.PixelHeight, 96, 96, (await bitmap.GetPixelsAsync()).ToArray());
                await encoder.FlushAsync();
                Console.WriteLine($"IMAGE: {path}; enabled={enabled}; DPI={root.XamlRoot.RasterizationScale}; window={manager.AppWindow.Size.Width}x{manager.AppWindow.Size.Height}; image={bitmap.PixelWidth}x{bitmap.PixelHeight}");
            }
            finally { manager.Close(); }
        }
    }
}
