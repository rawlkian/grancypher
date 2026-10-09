using System.ComponentModel;
using System.Runtime.InteropServices;
using Windows.System;

namespace GranblueBrowser.Interop;

// Clicking a native caption can leave the XAML island without a focused
// element, so routed key events are insufficient. Watch only this UI thread's
// keyboard messages and only while the main window is in the foreground.
internal sealed class WindowKeyboardShortcutListener : IDisposable
{
    private readonly nint _window;
    private readonly Func<VirtualKey, bool> _onPressed;
    private readonly HookProc _callback;
    private nint _hook;

    public WindowKeyboardShortcutListener(nint window, Func<VirtualKey, bool> onPressed)
    {
        _window = window;
        _onPressed = onPressed;
        _callback = OnKey;
        _hook = SetWindowsHookEx(2, _callback, 0, GetCurrentThreadId()); // WH_KEYBOARD, thread-local.
        if (_hook == 0)
            throw new Win32Exception(Marshal.GetLastWin32Error());
    }

    private nint OnKey(int code, nuint wParam, nint lParam)
    {
        if (code == 0 && (lParam.ToInt64() & (3L << 30)) == 0 &&
            GetForegroundWindow() == _window && _onPressed((VirtualKey)wParam)) return 1;
        return CallNextHookEx(_hook, code, wParam, lParam);
    }

    public void Dispose()
    {
        if (_hook == 0) return;
        UnhookWindowsHookEx(_hook);
        _hook = 0;
    }

    private delegate nint HookProc(int code, nuint wParam, nint lParam);
    [DllImport("user32.dll", SetLastError = true)] private static extern nint SetWindowsHookEx(int id, HookProc callback, nint module, uint thread);
    [DllImport("user32.dll")] private static extern bool UnhookWindowsHookEx(nint hook);
    [DllImport("user32.dll")] private static extern nint CallNextHookEx(nint hook, int code, nuint wParam, nint lParam);
    [DllImport("user32.dll")] private static extern nint GetForegroundWindow();
    [DllImport("kernel32.dll")] private static extern uint GetCurrentThreadId();
}
