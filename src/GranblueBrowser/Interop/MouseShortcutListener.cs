using System.ComponentModel;
using System.Runtime.InteropServices;
using GranblueBrowser.Services;

namespace GranblueBrowser.Interop;

// WebView2 can consume XBUTTON navigation before a DOM or XAML event is raised.
// Keep the hook on the UI thread, and only intercept bindings for this window.
internal sealed class MouseShortcutListener : IDisposable
{
    private readonly nint _window;
    private readonly Func<string, double, double, bool> _onPressed;
    private readonly HookProc _callback;
    private readonly HashSet<int> _consumed = [];
    private nint _hook;

    public MouseShortcutListener(nint window, Func<string, double, double, bool> onPressed)
    {
        _window = window;
        _onPressed = onPressed;
        _callback = OnMouseMessage;
        _hook = SetWindowsHookEx(14, _callback, GetModuleHandle(null), 0);
        if (_hook == 0) throw new Win32Exception(Marshal.GetLastWin32Error());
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
        if (code >= 0)
        {
            var message = (uint)wParam;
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
                    catch (Exception ex) { AppServices.Log($"Mouse shortcut failed: {ex.Message}"); }
                }
            }
        }
        return CallNextHookEx(_hook, code, wParam, lParam);
    }

    public void Dispose()
    {
        if (_hook == 0) return;
        UnhookWindowsHookEx(_hook);
        _hook = 0;
        _consumed.Clear();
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
