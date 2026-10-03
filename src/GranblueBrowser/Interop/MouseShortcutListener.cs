using System.ComponentModel;
using System.Runtime.InteropServices;
using GranblueBrowser.Services;

namespace GranblueBrowser.Interop;

// WebView2 can consume XBUTTON navigation before a DOM or XAML event is raised.
// A low-level hook shares the system input path. Never install it on the UI
// thread: loading WebView2 or constructing Settings must not stall the pointer.
// Callbacks run on the dedicated thread and must only read immutable snapshots
// and enqueue UI work; they must never access XAML or wait for the UI thread.
internal sealed class MouseShortcutListener : IDisposable
{
    private readonly nint _window;
    private readonly Func<string, double, double, bool> _onPressed;
    private readonly HookProc _callback;
    private readonly HashSet<int> _consumed = [];
    private readonly Thread _thread;
    private readonly ManualResetEventSlim _ready = new();
    private Exception? _startupError;
    private uint _threadId;
    private int _disposed;
    private nint _hook;
    public bool IsDisposed => Volatile.Read(ref _disposed) != 0;

    public MouseShortcutListener(nint window, Func<string, double, double, bool> onPressed)
    {
        _window = window;
        _onPressed = onPressed;
        _callback = OnMouseMessage;
        _thread = new Thread(RunMessageLoop) { IsBackground = true, Name = "Grancypher mouse shortcuts" };
        _thread.Start();
        if (!_ready.Wait(TimeSpan.FromSeconds(5)))
        {
            Dispose();
            throw new TimeoutException("Mouse input listener did not initialize.");
        }
        if (_startupError is not null)
        {
            Dispose();
            throw _startupError;
        }
    }

    private void RunMessageLoop()
    {
        try
        {
            _threadId = GetCurrentThreadId();
            PeekMessage(out _, 0, 0, 0, 0); // Create the queue before allowing shutdown posts.
            if (IsDisposed) return;
            _hook = SetWindowsHookEx(14, _callback, GetModuleHandle(null), 0);
            if (_hook == 0) throw new Win32Exception(Marshal.GetLastWin32Error());
            _ready.Set();
            while (!IsDisposed && GetMessage(out var message, 0, 0, 0) > 0)
            {
                TranslateMessage(in message);
                DispatchMessage(in message);
            }
        }
        catch (Exception ex) { _startupError = ex; }
        finally
        {
            _ready.Set();
            if (_hook != 0) UnhookWindowsHookEx(_hook);
            _hook = 0;
            _consumed.Clear();
        }
    }

    internal static int ButtonFromMessage(uint message, uint mouseData) => message switch
    {
        0x0201 or 0x0202 => 1,
        0x0204 or 0x0205 => 2,
        0x0207 or 0x0208 => 3,
        0x020B or 0x020C => (mouseData >> 16) switch { 1 => 4, 2 => 5, _ => 0 },
        _ => 0
    };

    private nint OnMouseMessage(int code, nuint wParam, nint lParam)
    {
        if (code >= 0 && !IsDisposed)
        {
            var message = (uint)wParam;
            if (message is not (0x0201 or 0x0202 or 0x0204 or 0x0205 or 0x0207 or 0x0208 or 0x020B or 0x020C))
                return CallNextHookEx(_hook, code, wParam, lParam);
            var data = Marshal.PtrToStructure<MouseData>(lParam);
            var button = ButtonFromMessage(message, data.MouseButtonData);
            if (button != 0)
            {
                var released = message is 0x0202 or 0x0205 or 0x0208 or 0x020C;
                if (released)
                {
                    if (_consumed.Remove(button)) return 1;
                }
                else if (GetForegroundWindow() == _window &&
                         GetAncestor(WindowFromPoint(data.Position), 2) == _window)
                {
                    try
                    {
                        var position = data.Position;
                        if (!ScreenToClient(_window, ref position))
                            return CallNextHookEx(_hook, code, wParam, lParam);
                        var scale = GetDpiForWindow(_window) / 96.0;
                        if (_onPressed(ShortcutService.WithModifiers($"Mouse{button}"),
                            position.X / scale, position.Y / scale))
                        {
                            _consumed.Add(button);
                            return 1;
                        }
                    }
                    catch { /* Never block system mouse input with diagnostics or UI work. */ }
                }
            }
        }
        return CallNextHookEx(_hook, code, wParam, lParam);
    }

    public void Dispose()
    {
        if (Interlocked.Exchange(ref _disposed, 1) != 0) return;
        if (_threadId != 0) PostThreadMessage(_threadId, 0x0012, 0, 0);
        // The callback never waits on UI work, so shutdown cannot deadlock it.
        if (Thread.CurrentThread != _thread && _thread.Join(TimeSpan.FromSeconds(1))) _ready.Dispose();
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Point { public int X; public int Y; }
    [StructLayout(LayoutKind.Sequential)]
    private struct MouseData
    {
        public Point Position;
        public uint MouseButtonData;
        public uint Flags;
        public uint Time;
        public nuint ExtraInfo;
    }
    private delegate nint HookProc(int code, nuint wParam, nint lParam);
    [StructLayout(LayoutKind.Sequential)]
    private struct Message
    {
        public nint Window;
        public uint Id;
        public nuint WParam;
        public nint LParam;
        public uint Time;
        public Point Position;
        public uint Private;
    }
    [DllImport("kernel32.dll")]
    private static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")]
    private static extern bool PeekMessage(out Message message, nint window, uint min, uint max, uint remove);
    [DllImport("user32.dll")]
    private static extern int GetMessage(out Message message, nint window, uint min, uint max);
    [DllImport("user32.dll")]
    private static extern bool TranslateMessage(in Message message);
    [DllImport("user32.dll")]
    private static extern nint DispatchMessage(in Message message);
    [DllImport("user32.dll")]
    private static extern bool PostThreadMessage(uint threadId, uint message, nuint wParam, nint lParam);
    [DllImport("user32.dll", SetLastError = true)]
    private static extern nint SetWindowsHookEx(int id, HookProc callback, nint module, uint thread);
    [DllImport("user32.dll")]
    private static extern bool UnhookWindowsHookEx(nint hook);
    [DllImport("user32.dll")]
    private static extern nint CallNextHookEx(nint hook, int code, nuint wParam, nint lParam);
    [DllImport("user32.dll")]
    private static extern nint GetForegroundWindow();
    [DllImport("user32.dll")]
    private static extern nint WindowFromPoint(Point point);
    [DllImport("user32.dll")]
    private static extern nint GetAncestor(nint hwnd, uint flags);
    [DllImport("user32.dll")]
    private static extern bool ScreenToClient(nint hwnd, ref Point point);
    [DllImport("user32.dll")]
    private static extern uint GetDpiForWindow(nint hwnd);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    private static extern nint GetModuleHandle(string? name);
}
