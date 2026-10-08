using System.Runtime.InteropServices;
using System.Text;

namespace GranblueBrowser.Interop;

// WinUI flyouts and Chromium dialogs have native windows of their own. Raise those windows rather
// than changing the main window or the user's permanent pinning preference.
internal sealed class SidebarMenuLayerController : IDisposable
{
    private readonly nint _owner;
    private readonly WinEventCallback _callback;
    private readonly Dictionary<nint, bool> _raised = [];
    private nint _hook;

    public SidebarMenuLayerController(nint owner)
    {
        _owner = owner;
        _callback = OnWindowEvent;
        // Chromium account prompts live in the WebView2 process, not the XAML UI thread.
        // Listen across processes, then restrict every candidate to this owner's window tree.
        _hook = SetWinEventHook(0x8002, 0x8003, 0, _callback, 0, 0, 0);
    }

    private void OnWindowEvent(nint hook, uint kind, nint hwnd, int objectId, int childId, uint thread, uint time)
    {
        if (objectId != 0 || childId != 0 || hwnd == 0 || hwnd == _owner) return;
        if (kind == 0x8003) { Restore(hwnd); return; }
        var name = new StringBuilder(256);
        GetClassName(hwnd, name, name.Capacity);
        var className = name.ToString();
        if (!className.Contains("PopupWindowSiteBridge", StringComparison.Ordinal) &&
            className != "Chrome_WidgetWin_1") return;
        // Ignore embedded browser surfaces; only independent popup windows can be raised.
        if (GetAncestor(hwnd, 2) != hwnd) return; // GA_ROOT
        var current = GetWindow(hwnd, 4); // GW_OWNER
        var seen = new HashSet<nint>();
        while (current != 0 && current != _owner && seen.Add(current))
        {
            var root = GetAncestor(current, 2);
            if (root == _owner) { current = _owner; break; }
            current = GetWindow(root != 0 ? root : current, 4);
        }
        if (current != _owner) return;
        if (!_raised.ContainsKey(hwnd)) _raised[hwnd] = (GetWindowLongPtr(hwnd, -20).ToInt64() & 8) != 0;
        Raise(hwnd);
    }

    private static void Raise(nint hwnd) =>
        SetWindowPos(hwnd, new nint(-1), 0, 0, 0, 0, 0x4000 | 0x0200 | 0x0010 | 0x0001 | 0x0002); // ASYNCWINDOWPOS, NOOWNERZORDER, TOPMOST, NOACTIVATE

    private void Restore(nint hwnd)
    {
        if (_raised.Remove(hwnd, out var wasTopmost) && IsWindow(hwnd))
            SetWindowPos(hwnd, new nint(wasTopmost ? -1 : -2), 0, 0, 0, 0, 0x4000 | 0x0200 | 0x0010 | 0x0001 | 0x0002);
    }

    public void Dispose()
    {
        if (_hook != 0) { UnhookWinEvent(_hook); _hook = 0; }
        foreach (var hwnd in _raised.Keys.ToArray()) Restore(hwnd);
    }

    private delegate void WinEventCallback(nint hook, uint kind, nint hwnd, int objectId, int childId, uint thread, uint time);
    [DllImport("user32.dll")] private static extern nint SetWinEventHook(uint min, uint max, nint module, WinEventCallback callback, uint process, uint thread, uint flags);
    [DllImport("user32.dll")] private static extern bool UnhookWinEvent(nint hook);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetClassName(nint hwnd, StringBuilder name, int count);
    [DllImport("user32.dll")] private static extern nint GetWindow(nint hwnd, uint command);
    [DllImport("user32.dll")] private static extern nint GetAncestor(nint hwnd, uint flags);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")] private static extern nint GetWindowLongPtr(nint hwnd, int index);
    [DllImport("user32.dll", SetLastError = true)] private static extern bool SetWindowPos(nint hwnd, nint after, int x, int y, int width, int height, uint flags);
    [DllImport("user32.dll")] private static extern bool IsWindow(nint hwnd);
}
