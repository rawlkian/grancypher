using System.Runtime.InteropServices;
using GranblueBrowser.Interop;
using Microsoft.UI.Input;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Windows.Graphics;
using WinRT.Interop;

namespace WindowSnapProbe;

public partial class App : Application
{
    private Window? _window;
    private WindowSnapController? _snap;
    private int _entered;
    private int _exited;

    public App() => InitializeComponent();

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        _window = new Window { Title = "Grancypher native title-bar input probe" };
        var title = new Grid { Height = 26, Background = new SolidColorBrush(Microsoft.UI.Colors.LightBlue) };
        title.Children.Add(new TextBlock { Text = "Title bar input regression probe", FontSize = 10,
            HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center });
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 3,
            Margin = new Thickness(0, 0, 5, 0), HorizontalAlignment = HorizontalAlignment.Right,
            VerticalAlignment = VerticalAlignment.Center };
        var minimize = CaptionButton("−");
        var maximize = CaptionButton("□");
        var close = CaptionButton("×");
        buttons.Children.Add(minimize);
        buttons.Children.Add(maximize);
        buttons.Children.Add(close);
        title.Children.Add(buttons);
        var root = new Grid();
        root.RowDefinitions.Add(new RowDefinition { Height = new GridLength(26) });
        root.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        root.Children.Add(title);
        _window.Content = new Border { BorderThickness = new Thickness(1),
            BorderBrush = new SolidColorBrush(Microsoft.UI.Colors.Gray), Background = new SolidColorBrush(Microsoft.UI.Colors.White),
            Child = root };
        var presenter = (OverlappedPresenter)_window.AppWindow.Presenter;
        presenter.SetBorderAndTitleBar(true, false); // Exactly the main window's frame configuration.
        presenter.IsAlwaysOnTop = true;
        _window.AppWindow.MoveAndResize(new RectInt32(200, 200, 600, 400));
        minimize.Click += (_, _) => presenter.Minimize();
        maximize.Click += (_, _) => { if (presenter.State == OverlappedPresenterState.Maximized) presenter.Restore(); else presenter.Maximize(); };
        close.Click += (_, _) => _window.Close();
        _snap = new WindowSnapController(_window.AppWindow, title, buttons, maximize);
        var input = InputNonClientPointerSource.GetForWindowId(_window.AppWindow.Id);
        input.EnteredMoveSize += (_, _) => Interlocked.Increment(ref _entered);
        input.ExitedMoveSize += (_, _) => Interlocked.Increment(ref _exited);
        var hwnd = WindowNative.GetWindowHandle(_window);
        var ready = false;
        title.Loaded += (_, _) =>
        {
            if (ready) return;
            ready = true;
            _ = Task.Run(() => RunInputChecks(hwnd));
        };
        _window.Activate();
    }

    private static Button CaptionButton(string text) => new() { Content = text, Width = 19, Height = 19,
        MinWidth = 19, MinHeight = 19, Padding = new Thickness(0), CornerRadius = new CornerRadius(5), FontSize = 9 };

    private async Task RunInputChecks(nint hwnd)
    {
        try
        {
            await Task.Delay(800);
            await UiAsync(() =>
            {
                var desktops = (IVirtualDesktopManager)new VirtualDesktopManager();
                desktops.GetWindowDesktopId(GetForegroundWindow(), out var desktop);
                desktops.MoveWindowToDesktop(hwnd, ref desktop);
            });
            await UiAsync(() => { _window!.Activate(); ShowWindow(hwnd, 5); SetForegroundWindow(hwnd); });
            var before = Bounds(hwnd);
            var scale = GetDpiForWindow(hwnd) / 96d;
            var start = ClientPoint(hwnd, 200, 13, scale);
            MovePointer(start.X, start.Y);
            await Task.Delay(150);
            GetCursorPos(out var actualCursor);
            var underPointer = WindowFromPoint(actualCursor);
            Console.WriteLine($"Input target: hwnd={hwnd}, foreground={GetForegroundWindow()}, underPointer={underPointer}, root={GetAncestor(underPointer, 2)}, visible={IsWindowVisible(hwnd)}, requested=({start.X},{start.Y}), actual=({actualCursor.X},{actualCursor.Y}), dpi={scale}");
            Check(GetAncestor(underPointer, 2) == hwnd, "input reaches the probe window");
            Check(HitTest(hwnd, start) == 2, "title is a native HTCAPTION region");
            Check(GetCursorHandle() == LoadCursor(0, (nint)32512), "title uses the normal arrow cursor");
            MouseButton(0x0002);
            await Task.Delay(120);
            MouseButton(0x0004);
            await Task.Delay(200);
            MovePointer(start.X + 90, start.Y + 45);
            await Task.Delay(200);
            Check(SameRect(before, Bounds(hwnd)), "single click followed by pointer movement does not move the window");

            await Task.Delay(600);
            start = ClientPoint(hwnd, 200, 13, scale);
            MovePointer(start.X, start.Y);
            MouseButton(0x0002);
            var enteredBefore = Volatile.Read(ref _entered);
            await Task.Delay(100);
            Check((GetAsyncKeyState(1) & 0x8000) != 0, "drag begins with the left button physically held");
            for (var step = 1; step <= 6; step++)
            {
                MovePointer(start.X + step * 15, start.Y + step * 7);
                await Task.Delay(80);
                var live = Bounds(hwnd);
                Check(Math.Abs(live.Left - before.Left - step * 15) <= 4 &&
                    Math.Abs(live.Top - before.Top - step * 7) <= 4, $"drag follows continuously at step {step}");
            }
            var dragged = Bounds(hwnd);
            Check(Math.Abs(dragged.Left - before.Left - 90) <= 4 && Math.Abs(dragged.Top - before.Top - 42) <= 4,
                "held-button drag follows the pointer by the expected distance");
            Check(Volatile.Read(ref _entered) > enteredBefore, "drag enters the native move loop used by Snap/FancyZones");
            Check(GetCursorHandle() == LoadCursor(0, (nint)32512), "drag keeps the arrow cursor, not a resize cursor");
            MouseButton(0x0004);
            await Task.Delay(180);
            var stopped = Bounds(hwnd);
            MovePointer(start.X + 180, start.Y + 95);
            await Task.Delay(200);
            Check(SameRect(stopped, Bounds(hwnd)), "releasing the button stops the drag immediately");
            Check(Volatile.Read(ref _exited) > 0, "release exits the native move loop");

            for (var attempt = 1; attempt <= 3; attempt++)
            {
                await Task.Delay(600);
                start = ClientPoint(hwnd, 200, 13, scale);
                MovePointer(start.X, start.Y);
                MouseButton(0x0002);
                MovePointer(start.X + 25, start.Y + 10);
                MouseButton(0x0004);
                await Task.Delay(180);
                var released = Bounds(hwnd);
                MovePointer(start.X + 90, start.Y + 45);
                await Task.Delay(100);
                Check(SameRect(released, Bounds(hwnd)), $"quick drag/release does not latch movement, attempt {attempt}");
            }

            await Task.Delay(600);
            start = ClientPoint(hwnd, 200, 13, scale);
            MovePointer(start.X, start.Y);
            Click();
            await Task.Delay(100);
            Click();
            await Task.Delay(350);
            Check(IsZoomed(hwnd), "title-bar double click maximizes");
            await UiAsync(() => ((OverlappedPresenter)_window!.AppWindow.Presenter).Restore());
            await Task.Delay(350);

            var maxPoint = await UiAsync(() =>
            {
                var region = InputNonClientPointerSource.GetForWindowId(_window!.AppWindow.Id)
                    .GetRegionRects(NonClientRegionKind.Maximize)[0];
                var point = new Point { X = region.X + region.Width / 2, Y = region.Y + region.Height / 2 };
                ClientToScreen(hwnd, ref point);
                return point;
            });
            Check(HitTest(hwnd, maxPoint) == 9, "maximize button is native HTMAXBUTTON for Snap Layout");
            MovePointer(maxPoint.X, maxPoint.Y);
            Click();
            await Task.Delay(350);
            Check(IsZoomed(hwnd), "custom maximize button still maximizes");
            await UiAsync(() => ((OverlappedPresenter)_window!.AppWindow.Presenter).Restore());
            await Task.Delay(250);
            Console.WriteLine($"PASS: all input checks; native move entries={_entered}, exits={_exited}");
            Environment.ExitCode = 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine(ex);
            Environment.ExitCode = 1;
        }
        finally
        {
            MouseButton(0x0004);
            await UiAsync(() => { _snap!.Dispose(); _window!.Close(); });
        }
    }

    private Task UiAsync(Action action) => UiAsync(() => { action(); return true; });
    private Task<T> UiAsync<T>(Func<T> action)
    {
        var result = new TaskCompletionSource<T>(TaskCreationOptions.RunContinuationsAsynchronously);
        _window!.DispatcherQueue.TryEnqueue(() =>
        {
            try { result.SetResult(action()); } catch (Exception ex) { result.SetException(ex); }
        });
        return result.Task;
    }

    private static void Check(bool condition, string description)
    {
        if (!condition) throw new InvalidOperationException("FAIL: " + description);
        Console.WriteLine("PASS: " + description);
    }
    private static Rect Bounds(nint hwnd) { GetWindowRect(hwnd, out var rect); return rect; }
    private static bool SameRect(Rect a, Rect b) => a.Left == b.Left && a.Top == b.Top && a.Right == b.Right && a.Bottom == b.Bottom;
    private static Point ClientPoint(nint hwnd, int x, int y, double scale)
    {
        var point = new Point { X = (int)Math.Round(x * scale), Y = (int)Math.Round(y * scale) };
        ClientToScreen(hwnd, ref point);
        return point;
    }
    private static int HitTest(nint hwnd, Point point) => (int)SendMessage(hwnd, 0x0084, 0,
        (nint)((point.X & 0xffff) | ((point.Y & 0xffff) << 16)));
    private static nint GetCursorHandle()
    {
        var info = new CursorInfo { Size = Marshal.SizeOf<CursorInfo>() };
        GetCursorInfo(ref info);
        return info.Cursor;
    }
    private static void MovePointer(int x, int y) => SetCursorPos(x, y);
    private static void Click() { MouseButton(0x0002); Thread.Sleep(40); MouseButton(0x0004); }
    private static void MouseButton(uint flags)
    {
        var input = new[] { new Input { Type = 0, Mouse = new MouseInput { Flags = flags } } };
        if (SendInput(1, input, Marshal.SizeOf<Input>()) != 1)
            throw new InvalidOperationException("SendInput failed: " + Marshal.GetLastWin32Error());
    }

    [StructLayout(LayoutKind.Sequential)] private struct Point { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] private struct Rect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] private struct CursorInfo { public int Size, Flags; public nint Cursor; public Point Position; }
    [StructLayout(LayoutKind.Sequential)] private struct Input { public uint Type; public MouseInput Mouse; }
    [StructLayout(LayoutKind.Sequential)] private struct MouseInput { public int X, Y; public uint Data, Flags, Time; public nuint ExtraInfo; }
    [DllImport("user32.dll")] private static extern bool SetForegroundWindow(nint hwnd);
    [DllImport("user32.dll")] private static extern nint GetForegroundWindow();
    [DllImport("user32.dll")] private static extern nint WindowFromPoint(Point point);
    [DllImport("user32.dll")] private static extern bool GetCursorPos(out Point point);
    [DllImport("user32.dll")] private static extern short GetAsyncKeyState(int key);
    [DllImport("user32.dll")] private static extern bool ShowWindow(nint hwnd, int command);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(nint hwnd);
    [DllImport("user32.dll")] private static extern nint GetAncestor(nint hwnd, uint flags);
    [DllImport("user32.dll")] private static extern bool GetWindowRect(nint hwnd, out Rect rect);
    [DllImport("user32.dll")] private static extern bool ClientToScreen(nint hwnd, ref Point point);
    [DllImport("user32.dll")] private static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] private static extern bool GetCursorInfo(ref CursorInfo info);
    [DllImport("user32.dll", EntryPoint = "LoadCursorW")] private static extern nint LoadCursor(nint instance, nint name);
    [DllImport("user32.dll")] private static extern bool IsZoomed(nint hwnd);
    [DllImport("user32.dll")] private static extern uint GetDpiForWindow(nint hwnd);
    [DllImport("user32.dll", EntryPoint = "SendMessageW")] private static extern nint SendMessage(nint hwnd, uint message, nuint wParam, nint lParam);
    [DllImport("user32.dll", SetLastError = true)] private static extern uint SendInput(uint count, Input[] input, int size);

    [ComImport, Guid("AA509086-5CA9-4C25-8F95-589D3C07B48A")]
    private class VirtualDesktopManager { }
    [ComImport, Guid("A5CD92FF-29BE-454C-8D04-D82879FB3F1B"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IVirtualDesktopManager
    {
        void IsWindowOnCurrentVirtualDesktop(nint window, [MarshalAs(UnmanagedType.Bool)] out bool current);
        void GetWindowDesktopId(nint window, out Guid desktop);
        void MoveWindowToDesktop(nint window, ref Guid desktop);
    }
}
