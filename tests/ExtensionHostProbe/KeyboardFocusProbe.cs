using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.Web.WebView2.Core;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunKeyboardFocusProbeAsync()
    {
        var bookmark = new Bookmark { Title = "Fixture", Url = "https://shortcut.test/bookmark" };
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        {
            HomeUrl = "about:blank", CheckForUpdatesOnStartup = false, LocalCacheEnabled = false,
            Bookmarks = [bookmark], WindowWidth = 700, WindowHeight = 700,
            ShortcutBindings = [
                new() { Gesture = "F5", Action = ShortcutActions.Reload },
                new() { Gesture = "Alt+Left", Action = ShortcutActions.Back },
                new() { Gesture = "Ctrl+1", Action = ShortcutActions.Bookmark, BookmarkId = bookmark.Id },
                new() { Gesture = "Mouse2", Action = ShortcutActions.Reload }
            ]
        }));
        await AppServices.InitializeAsync();
        AppServices.Settings.Current.ShortcutBindings.Single(x => x.Action == ShortcutActions.Bookmark).BookmarkId =
            AppServices.Settings.Current.Bookmarks.Single().Id;
        _window = new MainWindow();
        _window.Activate();
        _window.AppWindow.Move(new Windows.Graphics.PointInt32(80, 80));
        ((Microsoft.UI.Windowing.OverlappedPresenter)_window.AppWindow.Presenter).IsAlwaysOnTop = true;
        var pane = Field<BrowserPane>(_window, "PrimaryBrowser");
        var view = (WebView2)pane.FindName("GameView");
        await Until(() => Task.FromResult(view.CoreWebView2 is not null));
        var core = view.CoreWebView2;
        core.AddWebResourceRequestedFilter("https://shortcut.test/*", CoreWebView2WebResourceContext.All);
        core.WebResourceRequested += (_, e) => e.Response = core.Environment.CreateWebResourceResponse(
            new MemoryStream(Encoding.UTF8.GetBytes("<html><body><input id='editor'>Shortcut fixture</body></html>")).AsRandomAccessStream(), 200, "OK", "Content-Type: text/html");
        var navigations = 0;
        core.NavigationCompleted += (_, _) => navigations++;
        async Task Navigate(string path)
        {
            var before = navigations;
            pane.Navigate("https://shortcut.test/" + path);
            await Until(() => Task.FromResult(navigations > before));
        }
        await Navigate("first");
        var hwnd = WinRT.Interop.WindowNative.GetWindowHandle(_window);
        var thread = KeyboardProbeThread();
        var foregroundThread = KeyboardProbeWindowThread(KeyboardProbeGetForeground(), out _);
        var attached = thread != foregroundThread && KeyboardProbeAttach(thread, foregroundThread, true);
        try { _window.Activate(); KeyboardProbeForeground(hwnd); }
        finally { if (attached) KeyboardProbeAttach(thread, foregroundThread, false); }
        await Task.Delay(300);
        if (KeyboardProbeGetForeground() != hwnd) throw new Exception("Probe window could not acquire foreground input");
        foreach (var target in new[] { "SidebarHost", "TitleDragRegion" })
        {
            await Navigate("second");
            await KeyboardProbeClickAsync(Field<FrameworkElement>(_window, target), 2, 2);
            var before = navigations;
            await KeyboardProbeKeyAsync(0x74);
            await Until(() => Task.FromResult(navigations > before));
            if (navigations != before + 1) throw new Exception("Reload dispatched more than once");
            await KeyboardProbeKeyAsync(0x31, 0x11);
            await Until(() => Task.FromResult(core.Source.EndsWith("/bookmark") && !core.IsSuspended));
            await Until(async () => await core.ExecuteScriptAsync("document.readyState==='complete'") == "true");
            await KeyboardProbeKeyAsync(0x25, 0x12);
            await Until(() => Task.FromResult(core.Source.EndsWith("/second")));
            Console.WriteLine($"PASS: reload, bookmark and back after clicking {target}");
        }
        var button = Field<Button>(_window, "BackButton");
        button.Focus(FocusState.Programmatic);
        var buttonBefore = navigations;
        await KeyboardProbeKeyAsync(0x74);
        await Until(() => Task.FromResult(navigations > buttonBefore));
        Console.WriteLine("PASS: shortcut with sidebar button focus");

        // A bound right mouse button must still open the sidebar context menu.
        var split = Field<Microsoft.UI.Xaml.Controls.Primitives.ToggleButton>(_window, "SplitButton");
        await KeyboardProbeClickAsync(split, split.ActualWidth / 2, split.ActualHeight / 2, true);
        var root = Field<Grid>(_window, "RootGrid");
        await Until(() => Task.FromResult(VisualTreeHelper.GetOpenPopupsForXamlRoot(root.XamlRoot).Count > 0));
        var menuBefore = navigations;
        await KeyboardProbeKeyAsync(0x74);
        if (navigations != menuBefore) throw new Exception("Shortcut intercepted menu keyboard input");
        await KeyboardProbeKeyAsync(0x1B);
        Console.WriteLine("PASS: button right-click menu survives Mouse2 binding and retains keyboard input");

        view.Focus(FocusState.Programmatic);
        await core.ExecuteScriptAsync("document.getElementById('editor').focus()");
        var editorBefore = navigations;
        await KeyboardProbeKeyAsync(0x74);
        if (navigations != editorBefore) throw new Exception("Shortcut intercepted webpage editor");
        await core.ExecuteScriptAsync("document.getElementById('editor').blur()");
        await KeyboardProbeKeyAsync(0x74);
        await Until(() => Task.FromResult(navigations > editorBefore));
        if (navigations != editorBefore + 1) throw new Exception("Web shortcut dispatched more than once");
        Console.WriteLine("PASS: webpage editor protection and single shortcut dispatch");

        // A caption click starting with browser focus must work too.
        await KeyboardProbeClickAsync(Field<FrameworkElement>(_window, "TitleDragRegion"), 2, 2);
        var captionBefore = navigations;
        await KeyboardProbeKeyAsync(0x74);
        await Until(() => Task.FromResult(navigations > captionBefore));
        Console.WriteLine("PASS: caption shortcut after browser focus");

        typeof(MainWindow).GetMethod("SetSplitView", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)!
            .Invoke(_window, [true]);
        var secondary = Field<BrowserPane>(_window, "SecondaryBrowser");
        var secondaryView = (WebView2)secondary.FindName("GameView");
        await Until(() => Task.FromResult(secondaryView.CoreWebView2 is not null));
        secondaryView.Focus(FocusState.Programmatic);
        await KeyboardProbeClickAsync(Field<FrameworkElement>(_window, "SidebarHost"), 2, 2);
        var primaryBefore = navigations;
        await KeyboardProbeKeyAsync(0x31, 0x11);
        await Until(() => Task.FromResult(secondaryView.CoreWebView2.Source.EndsWith("/bookmark")));
        if (navigations != primaryBefore) throw new Exception("Shell shortcut navigated the inactive primary pane");
        Console.WriteLine("PASS: shell shortcut targets the active secondary pane");
        _window.Close();
        Exit();
    }

    private async Task KeyboardProbeClickAsync(FrameworkElement element, double x, double y, bool right = false)
    {
        var position = element.TransformToVisual(null).TransformPoint(new Windows.Foundation.Point(x, y));
        var hwnd = WinRT.Interop.WindowNative.GetWindowHandle(_window!);
        var point = new KeyboardProbePoint();
        KeyboardProbeClientToScreen(hwnd, ref point);
        var scale = element.XamlRoot.RasterizationScale;
        KeyboardProbeCursor(point.X + (int)(position.X * scale), point.Y + (int)(position.Y * scale));
        await Task.Delay(80);
        KeyboardProbeMouse(right ? 0x0008u : 0x0002u, 0, 0, 0, 0);
        KeyboardProbeMouse(right ? 0x0010u : 0x0004u, 0, 0, 0, 0);
        await Task.Delay(200);
    }

    private static async Task KeyboardProbeKeyAsync(byte key, byte modifier = 0)
    {
        if (modifier != 0) KeyboardProbeKey(modifier, 0, 0, 0);
        KeyboardProbeKey(key, 0, 0, 0);
        KeyboardProbeKey(key, 0, 2, 0);
        if (modifier != 0) KeyboardProbeKey(modifier, 0, 2, 0);
        await Task.Delay(250);
    }
    [StructLayout(LayoutKind.Sequential)] private struct KeyboardProbePoint { public int X, Y; }
    [DllImport("user32.dll", EntryPoint = "SetForegroundWindow")] private static extern bool KeyboardProbeForeground(nint hwnd);
    [DllImport("user32.dll", EntryPoint = "GetForegroundWindow")] private static extern nint KeyboardProbeGetForeground();
    [DllImport("kernel32.dll", EntryPoint = "GetCurrentThreadId")] private static extern uint KeyboardProbeThread();
    [DllImport("user32.dll", EntryPoint = "GetWindowThreadProcessId")] private static extern uint KeyboardProbeWindowThread(nint hwnd, out uint process);
    [DllImport("user32.dll", EntryPoint = "AttachThreadInput")] private static extern bool KeyboardProbeAttach(uint first, uint second, bool attach);
    [DllImport("user32.dll", EntryPoint = "ClientToScreen")] private static extern bool KeyboardProbeClientToScreen(nint hwnd, ref KeyboardProbePoint point);
    [DllImport("user32.dll", EntryPoint = "SetCursorPos")] private static extern bool KeyboardProbeCursor(int x, int y);
    [DllImport("user32.dll", EntryPoint = "mouse_event")] private static extern void KeyboardProbeMouse(uint flags, uint x, uint y, uint data, nuint extra);
    [DllImport("user32.dll", EntryPoint = "keybd_event")] private static extern void KeyboardProbeKey(byte key, byte scan, uint flags, nuint extra);
}
