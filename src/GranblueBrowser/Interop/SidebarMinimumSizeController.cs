using System.ComponentModel;
using System.Runtime.InteropServices;

namespace GranblueBrowser.Interop;

internal sealed class SidebarMinimumSizeController : IDisposable
{
    private readonly nint _window;
    private readonly Func<double> _minimumHeight;
    private readonly SubclassProc _callback;
    private const nuint SubclassId = 0x475343;
    public int MinimumHeight => Math.Max(480, (int)Math.Ceiling(_minimumHeight() * WindowInterop.GetDpiScale(_window)));

    public SidebarMinimumSizeController(nint window, Func<double> minimumHeight)
    {
        _window = window;
        _minimumHeight = minimumHeight;
        _callback = OnMessage;
        if (!SetWindowSubclass(window, _callback, SubclassId, 0)) throw new Win32Exception(Marshal.GetLastWin32Error());
    }

    private nint OnMessage(nint window, uint message, nuint wParam, nint lParam, nuint id, nuint data)
    {
        var result = DefSubclassProc(window, message, wParam, lParam);
        if (message == 0x24 && lParam != 0) // WM_GETMINMAXINFO
        {
            var limits = Marshal.PtrToStructure<MinMaxInfo>(lParam);
            limits.MinTrack.Y = Math.Max(limits.MinTrack.Y, MinimumHeight);
            Marshal.StructureToPtr(limits, lParam, false);
        }
        return result;
    }

    public void Dispose() => RemoveWindowSubclass(_window, _callback, SubclassId);
    [StructLayout(LayoutKind.Sequential)] private struct Point { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] private struct MinMaxInfo { public Point Reserved, MaxSize, MaxPosition, MinTrack, MaxTrack; }
    private delegate nint SubclassProc(nint window, uint message, nuint wParam, nint lParam, nuint id, nuint data);
    [DllImport("comctl32.dll", SetLastError = true)] [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetWindowSubclass(nint window, SubclassProc callback, nuint id, nuint data);
    [DllImport("comctl32.dll")] [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool RemoveWindowSubclass(nint window, SubclassProc callback, nuint id);
    [DllImport("comctl32.dll")] private static extern nint DefSubclassProc(nint window, uint message, nuint wParam, nint lParam);
}
