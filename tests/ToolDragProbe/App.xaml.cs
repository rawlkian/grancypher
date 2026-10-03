using System.Runtime.InteropServices;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Windows.ApplicationModel.DataTransfer;
using WinRT.Interop;

namespace ToolDragProbe;

public partial class App : Application
{
    private Window? _window;
    private bool _injectedMouseDown;
    private bool _movedCursor;
    public App() => InitializeComponent();
    protected override async void OnLaunched(LaunchActivatedEventArgs args)
    {
        GetCursorPos(out var originalCursor);
        try
        {
            var panel = new StackPanel { Width = 50, HorizontalAlignment = HorizontalAlignment.Left };
            var root = new Grid { Padding = new Thickness(30) };
            var host = new ScrollViewer { Content = panel, VerticalScrollMode = ScrollMode.Disabled, VerticalScrollBarVisibility = ScrollBarVisibility.Hidden };
            root.Children.Add(host);
            _window = new Window { Title = "Native toolbar drag probe", Content = root };
            ((Microsoft.UI.Windowing.OverlappedPresenter)_window.AppWindow.Presenter).IsAlwaysOnTop = true;
            _window.AppWindow.Resize(new Windows.Graphics.SizeInt32(400, 400));
            var work = Microsoft.UI.Windowing.DisplayArea.GetFromWindowId(_window.AppWindow.Id, Microsoft.UI.Windowing.DisplayAreaFallback.Primary).WorkArea;
            _window.AppWindow.Move(new Windows.Graphics.PointInt32(work.X + work.Width - 450, work.Y + 100));
            var clicks = 0;
            root.AddHandler(UIElement.PointerPressedEvent, new Microsoft.UI.Xaml.Input.PointerEventHandler((_,e)=>Console.WriteLine("Pressed visual: " + e.OriginalSource.GetType().Name + " at " + e.GetCurrentPoint(root).Position)), true);
            var starts = 0;
            var drops = 0;
            Exception? error = null;
            var first = new Button { Content = new FontIcon { Glyph = "\uE713" }, Style = (Style)Resources["SidebarButtonStyle"] };
            var toggle = new ToggleButton { Content = new FontIcon { Glyph = "\uE718" }, Style = (Style)Resources["SidebarToggleButtonStyle"] };
            var last = new Button { Content = "More", Width = 50, Height = 24 };
            panel.Children.Add(first); panel.Children.Add(toggle); panel.Children.Add(last);
            foreach (var button in new ButtonBase[] { first, toggle })
            {
                button.Click += (_, _) => clicks++;
                button.CanDrag = true;
                button.AllowDrop = true;
                ButtonDragStarter.Attach(button, ex => error = ex);
                button.DragStarting += (_, e) => { starts++; Console.WriteLine("Drag started: " + (button == first ? "first" : "toggle")); e.Data.SetData("Grancypher.ToolId", button == first ? "first" : "toggle"); e.Data.RequestedOperation = DataPackageOperation.Move; };
                button.DragOver += (_, e) => { Console.WriteLine("Drag over: " + (button == first ? "first" : "toggle") + " formats=" + string.Join(',',e.DataView.AvailableFormats)); if (e.DataView.Contains("Grancypher.ToolId")) { e.AcceptedOperation = DataPackageOperation.Move; e.Handled = true; } };
                button.DropCompleted += (_, e) => Console.WriteLine("Completed: " + e.DropResult);
                button.Drop += async (_, e) =>
                {
                    var deferral = e.GetDeferral();
                    try
                    {
                        var source = await e.DataView.GetDataAsync("Grancypher.ToolId") as string;
                        var sourceButton = source == "first" ? (ButtonBase)first : toggle;
                        panel.Children.Remove(sourceButton);
                        panel.Children.Insert(panel.Children.IndexOf(button) + 1, sourceButton);
                        drops++;
                    }
                    catch (Exception ex) { error = ex; }
                    finally { deferral.Complete(); }
                };
            }
            _window.Activate();
            var desktops = (IVirtualDesktopManager)new VirtualDesktopManager();
            desktops.GetWindowDesktopId(GetForegroundWindow(), out var desktop);
            desktops.MoveWindowToDesktop(WindowNative.GetWindowHandle(_window), ref desktop);
            ShowWindow(WindowNative.GetWindowHandle(_window), 5);
            _window.AppWindow.Show(true);
            await Task.Delay(500);
            async Task Drag(ButtonBase source, ButtonBase destination)
            {
                root.UpdateLayout();
                await Task.Delay(300);
                var hwnd = WindowNative.GetWindowHandle(_window);
                SetWindowPos(hwnd, new nint(-1), 0,0,0,0, 0x43);
                SetForegroundWindow(hwnd);
                var scale = root.XamlRoot.RasterizationScale;
                Console.WriteLine($"Scale={scale}; native DPI={GetDpiForWindow(hwnd)}; window={_window.AppWindow.Position.X},{_window.AppWindow.Position.Y}");
                NativePoint Center(ButtonBase button)
                {
                    var point = button.TransformToVisual(root).TransformPoint(new Windows.Foundation.Point(button.ActualWidth / 2, button.ActualHeight * .75));
                    Console.WriteLine("Client point=" + point);
                    var screen = new NativePoint { X = (int)Math.Round(point.X * scale), Y = (int)Math.Round(point.Y * scale) };
                    ClientToScreen(hwnd, ref screen);
                    return screen;
                }
                var from = Center(source); var to = Center(destination);
                Console.WriteLine($"Drag coordinates: {from.X},{from.Y} -> {to.X},{to.Y}");
                Console.WriteLine($"Hit HWND={WindowFromPoint(from)}; root={GetAncestor(WindowFromPoint(from),2)}; foreground={GetForegroundWindow()}; target={hwnd}");
                GetWindowRect(hwnd, out var bounds);
                Console.WriteLine($"Visible={IsWindowVisible(hwnd)}; bounds={bounds.Left},{bounds.Top},{bounds.Right},{bounds.Bottom}");
                if (GetAncestor(WindowFromPoint(from),2) != hwnd)
                    throw new InvalidOperationException("Input probe blocked: another window covers the test window. No mouse input was sent.");
                await Task.Run(() =>
                {
                    _movedCursor = true;
                    SetCursorPos(from.X, from.Y);
                    _injectedMouseDown = true;
                    SendMouse(2); Thread.Sleep(100);
                    for (var step = 1; step <= 12; step++)
                    {
                        if (GetForegroundWindow() != hwnd)
                            throw new InvalidOperationException("Input probe interrupted: the test window lost focus.");
                        SetCursorPos(from.X + (to.X - from.X) * step / 12, from.Y + (to.Y - from.Y) * step / 12);
                        Thread.Sleep(60);
                    }
                    Thread.Sleep(150); SendMouse(4); _injectedMouseDown = false;
                });
                await Task.Delay(300);
                if (error is not null) throw error;
            }
            await Drag(first, toggle);
            Assert(starts == 1 && drops == 1 && panel.Children[0] == toggle, $"Button drag did not reorder; starts={starts}, drops={drops}, clicks={clicks}");
            Assert(clicks == 0 && toggle.IsChecked != true, "Dragging accidentally activated a tool");
            await Drag(toggle, first);
            Assert(starts == 2 && drops == 2 && panel.Children[0] == first && panel.Children[2] == last, $"Toggle drag or fixed More position failed; starts={starts}, drops={drops}, clicks={clicks}");
            Assert(clicks == 0 && toggle.IsChecked != true, "Dragging toggled the source");
            Console.WriteLine("PASS: native mouse drag reorders Button and ToggleButton through a ScrollViewer without clicks; More stays last.");
        }
        catch (Exception ex) { Console.Error.WriteLine(ex); Environment.ExitCode = 1; }
        finally { if (_injectedMouseDown) SendMouse(4); if (_movedCursor) SetCursorPos(originalCursor.X, originalCursor.Y); _window?.Close(); Exit(); }
    }
    private static void Assert(bool value, string message) { if (!value) throw new Exception(message); }
    private static void SendMouse(uint flags)
    {
        var sent = SendInput(1, [new Input { Type = 0, Mouse = new MouseInput { Flags = flags } }], Marshal.SizeOf<Input>());
        Console.WriteLine($"Mouse {flags}: sent={sent}, size={Marshal.SizeOf<Input>()}");
    }
    [StructLayout(LayoutKind.Sequential)] private struct NativePoint { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] private struct Rect { public int Left,Top,Right,Bottom; }
    [StructLayout(LayoutKind.Sequential)] private struct Input { public uint Type; public MouseInput Mouse; }
    [StructLayout(LayoutKind.Sequential)] private struct MouseInput { public int X, Y; public uint Data, Flags, Time; public nuint ExtraInfo; }
    [DllImport("user32.dll")] private static extern bool GetCursorPos(out NativePoint point);
    [DllImport("user32.dll")] private static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] private static extern bool ClientToScreen(nint hwnd, ref NativePoint point);
    [DllImport("user32.dll")] private static extern bool SetForegroundWindow(nint hwnd);
    [DllImport("user32.dll")] private static extern bool ShowWindow(nint hwnd,int command);
    [DllImport("user32.dll")] private static extern bool SetWindowPos(nint hwnd,nint after,int x,int y,int width,int height,uint flags);
    [DllImport("user32.dll")] private static extern nint GetForegroundWindow();
    [DllImport("user32.dll")] private static extern nint WindowFromPoint(NativePoint point);
    [DllImport("user32.dll")] private static extern nint GetAncestor(nint hwnd,uint flags);
    [DllImport("user32.dll")] private static extern bool GetWindowRect(nint hwnd,out Rect rect);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(nint hwnd);
    [DllImport("user32.dll")] private static extern uint GetDpiForWindow(nint hwnd);
    [DllImport("user32.dll")] private static extern uint SendInput(uint count, Input[] inputs, int size);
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
