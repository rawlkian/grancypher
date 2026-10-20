using System.Runtime.InteropServices;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Interop;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Windows.Graphics;
using WinRT.Interop;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunFloatingBookmarkCornersProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"),
            JsonSerializer.Serialize(new AppSettings { HomeUrl = "about:blank", CheckForUpdatesOnStartup = false }));
        await AppServices.InitializeAsync();
        var settings = AppServices.Settings.Current;
        settings.Bookmarks = [new Bookmark { Title = "Corner fixture", Url = "https://example.test/" }];
        settings.BookmarkFloatDisplay = BookmarkFloatDisplay.Full;
        settings.AutoFlipDockedPanels = false;
        _window = new MainWindow();
        _window.AppWindow.MoveAndResize(new RectInt32(500, 180, 720, 700));
        _window.AppWindow.Show(false);
        var floating = new FloatingBookmarkWindow(_window);
        floating.Activate();
        var hwnd = WindowNative.GetWindowHandle(floating);
        foreach (var material in new[] { SurfaceMode.Solid, SurfaceMode.Mica, SurfaceMode.Acrylic })
        foreach (var scale in new[] { .75, 1, 2 })
        foreach (var side in new[] { TarouDockMode.None, TarouDockMode.Left, TarouDockMode.Right })
        {
            settings.SurfaceMode = material;
            settings.BookmarkBarScale = scale;
            settings.BookmarkFloatDocked = side != TarouDockMode.None;
            settings.BookmarkFloatSide = side == TarouDockMode.Left ? BookmarkFloatSide.Left : BookmarkFloatSide.Right;
            floating.RefreshAppearance();
            floating.RefreshBookmarks();
            floating.SetAlwaysOnTop(true);
            await Task.Delay(120);
            var surface = Field<Border>(floating, "_surface");
            var expected = 8 * scale;
            if (surface.CornerRadius.TopLeft != (side == TarouDockMode.Right ? 0 : expected) ||
                surface.CornerRadius.TopRight != (side == TarouDockMode.Left ? 0 : expected))
                throw new Exception("Unexpected XAML corner geometry");
            if (!WindowInterop.HasContentSiteRegion(hwnd)) throw new Exception("WinUI backdrop child is not clipped");
            if (ReadDwmAttribute(hwnd, 33, out var cornerPolicy, sizeof(int)) == 0 && cornerPolicy != 1)
                throw new Exception("System corner rendering is still enabled");
            if (ReadDwmAttribute(hwnd, 1, out var nativeFrame, sizeof(int)) == 0 && nativeFrame != 0)
                throw new Exception("System non-client frame rendering is still enabled");
            var cover = Field<Border>(floating, "_backgroundCover");
            var frame = Field<Microsoft.UI.Xaml.Controls.Grid>(floating, "_frame");
            if (cover.CornerRadius != new Microsoft.UI.Xaml.CornerRadius(0) ||
                cover.ActualWidth < frame.ActualWidth || cover.ActualHeight < frame.ActualHeight)
                throw new Exception("Bookmark fill is smaller than the background window");
            var region = CreateRectRgn(0, 0, 0, 0);
            try
            {
                if (GetWindowRgn(hwnd, region) <= 0) throw new Exception("Outer window is not clipped");
                var size = floating.AppWindow.Size;
                if (PtInRegion(region, 0, size.Height / 2) == 0 || PtInRegion(region, size.Width / 2, 0) == 0)
                    throw new Exception("Native outline cuts into straight edges");
                if ((PtInRegion(region, 0, 0) != 0) != (side == TarouDockMode.Right) ||
                    (PtInRegion(region, size.Width - 2, 0) != 0) != (side == TarouDockMode.Left))
                    throw new Exception("Native corner shape does not match docking edge");
                var bitmap = new Microsoft.UI.Xaml.Media.Imaging.RenderTargetBitmap();
                await bitmap.RenderAsync(frame, size.Width, size.Height);
                var buffer = await bitmap.GetPixelsAsync();
                var pixels = new byte[buffer.Length];
                using (var reader = Windows.Storage.Streams.DataReader.FromBuffer(buffer)) reader.ReadBytes(pixels);
                var minimumAlpha = ((SolidColorBrush)cover.Background).Color.A;
                for (var y = 0; y < bitmap.PixelHeight; y++)
                for (var x = 0; x < bitmap.PixelWidth; x++)
                {
                    if (x > 32 && y > 32 && x < bitmap.PixelWidth - 33 && y < bitmap.PixelHeight - 33) continue;
                    if (PtInRegion(region, x, y) != 0 && pixels[(y * bitmap.PixelWidth + x) * 4 + 3] < minimumAlpha)
                        throw new Exception($"Unpainted background edge at {x},{y}; material={material}; scale={scale}; side={side}");
                }
            }
            finally { DeleteObject(region); }
            Console.WriteLine($"PASS: floating corners material={material}; scale={scale}; side={side}");
        }
        if (Environment.GetCommandLineArgs().Contains("--hold-floating-corners"))
        {
            settings.BookmarkFloatDocked = false;
            settings.BookmarkBarScale = 2;
            settings.BookmarkFloatFullWidth = 76;
            settings.MaterialStrength = .6;
            settings.Bookmarks = new[] { "主页", "共斗", "救援", "肉", "HL", "沙盒", "林" }
                .Select(title => new Bookmark { Title = title, IconText = title, Url = "https://example.test/" }).ToList();
            _window.AppWindow.MoveAndResize(new RectInt32(500, 80, 720, 1200));
            floating.RefreshAppearance();
            floating.RefreshBookmarks();
            floating.SetAlwaysOnTop(true);
            await Task.Delay(200);
            var output = Path.GetFullPath("artifacts/bookmark-edge-inspection-20261020");
            Directory.CreateDirectory(output);
            File.WriteAllText(Path.Combine(output, "capture-ready.json"), JsonSerializer.Serialize(new { hwnd = hwnd.ToInt64(), dpi = WindowInterop.GetDpiScale(hwnd) }));
            for (var i = 0; i < 600 && !File.Exists(Path.Combine(output, "capture-done-final")); i++) await Task.Delay(100);
        }
        floating.Close();
        _window.Close();
        Environment.Exit(0);
    }

    [DllImport("gdi32.dll")] private static extern nint CreateRectRgn(int left, int top, int right, int bottom);
    [DllImport("user32.dll")] private static extern int GetWindowRgn(nint hwnd, nint region);
    [DllImport("gdi32.dll")] private static extern int PtInRegion(nint region, int x, int y);
    [DllImport("dwmapi.dll", EntryPoint = "DwmGetWindowAttribute")]
    private static extern int ReadDwmAttribute(nint hwnd, uint attribute, out int value, int size);
}
