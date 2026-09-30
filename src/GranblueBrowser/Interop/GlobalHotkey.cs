using System.Runtime.InteropServices;

namespace GranblueBrowser.Interop;

internal sealed partial class GlobalHotkey : IDisposable
{
    private const int HotkeyId = 0x4742;
    private const uint WmHotkey = 0x0312;
    private const nuint SubclassId = 0x4742;

    private readonly nint _hwnd;
    private readonly Action _callback;
    private readonly SubclassProc _subclassProc;
    private bool _disposed;

    public GlobalHotkey(nint hwnd, string gesture, Action callback)
    {
        if (!Services.ShortcutService.TryGetHotkey(gesture, out var modifiers, out var key) || modifiers == 0)
            throw new InvalidOperationException("老板键必须是有效的键盘组合键。");
        _hwnd = hwnd;
        _callback = callback;
        _subclassProc = WindowProcedure;

        if (!SetWindowSubclass(_hwnd, _subclassProc, SubclassId, 0))
        {
            throw new InvalidOperationException("无法监听窗口消息。");
        }

        if (!RegisterHotKey(_hwnd, HotkeyId, modifiers, key))
        {
            RemoveWindowSubclass(_hwnd, _subclassProc, SubclassId);
            throw new InvalidOperationException($"{gesture} 已被其他程序占用。");
        }
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        UnregisterHotKey(_hwnd, HotkeyId);
        RemoveWindowSubclass(_hwnd, _subclassProc, SubclassId);
    }

    public static bool IsAvailable(string gesture)
    {
        if (!Services.ShortcutService.TryGetHotkey(gesture, out var modifiers, out var key)) return true;
        const int probeId = 0x4743;
        if (!RegisterHotKey(0, probeId, modifiers, key)) return false;
        UnregisterHotKey(0, probeId);
        return true;
    }

    private nint WindowProcedure(nint hwnd, uint message, nuint wParam, nint lParam, nuint id, nuint data)
    {
        if (message == WmHotkey && (int)wParam == HotkeyId)
        {
            _callback();
            return 0;
        }

        return DefSubclassProc(hwnd, message, wParam, lParam);
    }

    private delegate nint SubclassProc(nint hwnd, uint message, nuint wParam, nint lParam, nuint id, nuint data);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool RegisterHotKey(nint hwnd, int id, uint modifiers, uint virtualKey);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool UnregisterHotKey(nint hwnd, int id);

    [DllImport("comctl32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetWindowSubclass(nint hwnd, SubclassProc callback, nuint id, nuint data);

    [DllImport("comctl32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool RemoveWindowSubclass(nint hwnd, SubclassProc callback, nuint id);

    [DllImport("comctl32.dll")]
    private static extern nint DefSubclassProc(nint hwnd, uint message, nuint wParam, nint lParam);
}
