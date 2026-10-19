using System.Runtime.InteropServices;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Interop;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml.Controls;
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
            await Task.Delay(120);
            var surface = Field<Border>(floating, "_surface");
            var expected = 8 * scale;
            if (surface.CornerRadius.TopLeft != (side == TarouDockMode.Right ? 0 : expected) ||
                surface.CornerRadius.TopRight != (side == TarouDockMode.Left ? 0 : expected))
                throw new Exception("Unexpected XAML corner geometry");
            if (!WindowInterop.HasContentSiteRegion(hwnd)) throw new Exception("WinUI backdrop child is not clipped");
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
            }
            finally { DeleteObject(region); }
            Console.WriteLine($"PASS: floating corners material={material}; scale={scale}; side={side}");
        }
        floating.Close();
        _window.Close();
        Environment.Exit(0);
    }

    [DllImport("gdi32.dll")] private static extern nint CreateRectRgn(int left, int top, int right, int bottom);
    [DllImport("user32.dll")] private static extern int GetWindowRgn(nint hwnd, nint region);
    [DllImport("gdi32.dll")] private static extern int PtInRegion(nint region, int x, int y);
}
