using System.Runtime.InteropServices;
using System.Text;
using Windows.Graphics;

namespace GranblueBrowser.Interop;

internal enum WindowFlatEdge { None, Left, Right }

internal static partial class WindowInterop
{
    private const int GwlExStyle = -20;
    private const int GwlStyle = -16;
    private const int GwlHwndParent = -8;
    private const int WsExLayered = 0x00080000;
    private const int WsExToolWindow = 0x00000080;
    private const int WsExWindowEdge = 0x00000100;
    private const uint LwaAlpha = 0x00000002;
    private const int SwHide = 0;
    private const int SwShow = 5;

    public static void SetOpacity(nint hwnd, double opacity, bool allowInvisible = false)
    {
        opacity = Math.Clamp(opacity, allowInvisible ? 0 : 0.35, 1.0);
        var style = GetWindowLongPtr(hwnd, GwlExStyle).ToInt64();
        SetWindowLongPtr(hwnd, GwlExStyle, new nint(style | WsExLayered));
        SetLayeredWindowAttributes(hwnd, 0, (byte)Math.Round(opacity * 255), LwaAlpha);
    }

    public static void SetVisible(nint hwnd, bool visible)
    {
        ShowWindow(hwnd, visible ? SwShow : SwHide);
        if (visible)
        {
            SetForegroundWindow(hwnd);
        }
    }

    public static void SetOwner(nint child, nint owner)
    {
        if (child != default && child != owner)
            SetWindowLongPtr(child, GwlHwndParent, owner);
    }

    public static bool SetRoundedRegions(nint hwnd, IReadOnlyList<RectInt32> rectangles,
        int cornerDiameter, WindowFlatEdge flatEdge = WindowFlatEdge.None)
    {
        if (hwnd == default || rectangles.Count == 0) return false;
        var combined = CreateRectRgn(0, 0, 0, 0);
        if (combined == default) return false;
        foreach (var rect in rectangles)
        {
            if (!AddShapedRect(combined, rect, cornerDiameter, flatEdge, 0, 0))
            {
                DeleteObject(combined);
                return false;
            }
        }
        // WinUI renders its XAML tree in a separate DesktopChildSiteBridge HWND.
        // Clipping only the outer HWND leaves that child composition surface (and
        // its rectangular background) visible outside the desired button shapes.
        if (SetWindowRgn(hwnd, combined, false) != 0)
        {
            var contentSite = FindContentSite(hwnd);
            if (contentSite == default)
            {
                RedrawWindow(hwnd, nint.Zero, nint.Zero, 0x181);
                return false;
            }
            if (!GetWindowRect(hwnd, out var outer) || !GetWindowRect(contentSite, out var inner))
            {
                RedrawWindow(hwnd, nint.Zero, nint.Zero, 0x181);
                return false;
            }
            var offsetX = outer.Left - inner.Left;
            var offsetY = outer.Top - inner.Top;
            var childRegion = CreateRectRgn(0, 0, 0, 0);
            if (childRegion == default)
            {
                RedrawWindow(hwnd, nint.Zero, nint.Zero, 0x181);
                return false;
            }
            foreach (var rect in rectangles)
            {
                if (!AddShapedRect(childRegion, rect, cornerDiameter, flatEdge, offsetX, offsetY))
                {
                    DeleteObject(childRegion);
                    RedrawWindow(hwnd, nint.Zero, nint.Zero, 0x181);
                    return false;
                }
            }
            // SetWindowRgn takes ownership after success.
            if (SetWindowRgn(contentSite, childRegion, false) != 0)
            {
                // Redraw once after both regions are updated. Redrawing the parent first
                // briefly exposes the old child surface when the left-docked bar expands.
                RedrawWindow(hwnd, nint.Zero, nint.Zero, 0x181);
                return true;
            }
            DeleteObject(childRegion);
            RedrawWindow(hwnd, nint.Zero, nint.Zero, 0x181);
            return false;
        }
        DeleteObject(combined);
        return false;
    }

    private static bool AddShapedRect(nint region, RectInt32 rect, int cornerDiameter,
        WindowFlatEdge flatEdge, int offsetX, int offsetY)
    {
        var left = rect.X + offsetX;
        var top = rect.Y + offsetY;
        var right = left + rect.Width;
        var bottom = top + rect.Height;
        var rounded = CreateRoundRectRgn(left, top, right, bottom, cornerDiameter, cornerDiameter);
        if (rounded == default) return false;
        var result = CombineRgn(region, region, rounded, 2); // RGN_OR
        DeleteObject(rounded);
        if (result == 0) return false;
        if (flatEdge == WindowFlatEdge.None) return true;
        var radius = Math.Min(Math.Max(1, cornerDiameter / 2), rect.Width);
        var square = flatEdge == WindowFlatEdge.Left
            ? CreateRectRgn(left, top, left + radius, bottom)
            : CreateRectRgn(right - radius, top, right, bottom);
        if (square == default) return false;
        result = CombineRgn(region, region, square, 2);
        DeleteObject(square);
        return result != 0;
    }

    public static bool HasContentSiteRegion(nint hwnd)
    {
        var contentSite = FindContentSite(hwnd);
        if (contentSite == default) return false;
        var region = CreateRectRgn(0, 0, 0, 0);
        if (region == default) return false;
        var result = GetWindowRgn(contentSite, region) > 0;
        DeleteObject(region);
        return result;
    }

    private static nint FindContentSite(nint hwnd)
    {
        nint found = default;
        EnumChildWindows(hwnd, (child, _) =>
        {
            var name = new StringBuilder(80);
            GetClassName(child, name, name.Capacity);
            if (!name.ToString().Contains("DesktopChildSiteBridge", StringComparison.Ordinal)) return true;
            found = child;
            return false;
        }, default);
        return found;
    }

    public static void UseNormalRoundedFrame(nint hwnd)
    {
        var round = 2; // DWMNCRP_ROUND, matching the main window's standard corners.
        DwmSetWindowAttribute(hwnd, 33, in round, sizeof(int));
        var noBorderColor = unchecked((int)0xFFFFFFFE); // DWMWA_COLOR_NONE
        DwmSetWindowAttribute(hwnd, 34, in noBorderColor, sizeof(int));
    }

    public static void UseCustomRoundedFrame(nint hwnd)
    {
        // The XAML surface and window region own the outline. DWM must not
        // composite a second frame/corner outside that custom-painted surface.
        var disabled = 1; // DWMNCRP_DISABLED / DWMWCP_DONOTROUND
        DwmSetWindowAttribute(hwnd, 2, in disabled, sizeof(int));
        DwmSetWindowAttribute(hwnd, 33, in disabled, sizeof(int));
        var noBorderColor = unchecked((int)0xFFFFFFFE); // DWMWA_COLOR_NONE
        DwmSetWindowAttribute(hwnd, 34, in noBorderColor, sizeof(int));
    }

    public static void RemoveFloatingWindowEdge(nint hwnd)
    {
        const long windowChrome = 0x00CF0000; // caption, resizing border, system/min/max buttons
        const long popup = unchecked((long)0x80000000);
        var windowStyle = GetWindowLongPtr(hwnd, GwlStyle).ToInt64();
        SetWindowLongPtr(hwnd, GwlStyle, new nint((windowStyle & ~windowChrome) | popup));
        var style = GetWindowLongPtr(hwnd, GwlExStyle).ToInt64();
        SetWindowLongPtr(hwnd, GwlExStyle,
            new nint((style & ~WsExWindowEdge) | WsExToolWindow));
        // Refresh the non-client frame without moving or activating the window.
        SetWindowPos(hwnd, default, 0, 0, 0, 0, 0x0020 | 0x0010 | 0x0004 | 0x0002 | 0x0001);
    }

    public static bool TryGetCursorPosition(out PointInt32 position)
    {
        if (GetCursorPos(out var point))
        {
            position = new PointInt32(point.X, point.Y);
            return true;
        }

        position = default;
        return false;
    }

    public static void ShowHorizontalResizeCursor()
    {
        const int idcSizeWestEast = 32644;
        var cursor = LoadCursor(default, new nint(idcSizeWestEast));
        if (cursor != default) SetCursor(cursor);
    }

    public static double GetDpiScale(nint hwnd)
    {
        var dpi = GetDpiForWindow(hwnd);
        return dpi == 0 ? 1 : dpi / 96.0;
    }

    public static bool TryGetVisibleBounds(nint hwnd, out RectInt32 bounds)
    {
        if (DwmGetWindowAttribute(hwnd, 9, out var rect, (uint)Marshal.SizeOf<NativeRect>()) == 0)
        {
            bounds = new RectInt32(rect.Left, rect.Top, rect.Right - rect.Left, rect.Bottom - rect.Top);
            return true;
        }
        bounds = default;
        return false;
    }


    [StructLayout(LayoutKind.Sequential)]
    private struct NativePoint
    {
        public int X;
        public int Y;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeRect
    {
        public int Left;
        public int Top;
        public int Right;
        public int Bottom;
    }

    [LibraryImport("dwmapi.dll")]
    private static partial int DwmGetWindowAttribute(nint hwnd, uint attribute, out NativeRect value, uint size);

    [LibraryImport("dwmapi.dll")]
    private static partial int DwmSetWindowAttribute(nint hwnd, uint attribute, in int value, uint size);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool GetCursorPos(out NativePoint point);

    [LibraryImport("user32.dll", EntryPoint = "LoadCursorW")]
    private static partial nint LoadCursor(nint instance, nint name);

    [LibraryImport("user32.dll")]
    private static partial nint SetCursor(nint cursor);

    [LibraryImport("user32.dll")]
    private static partial uint GetDpiForWindow(nint hwnd);

    [LibraryImport("user32.dll", EntryPoint = "GetWindowLongPtrW")]
    private static partial nint GetWindowLongPtr(nint hwnd, int index);

    [LibraryImport("user32.dll", EntryPoint = "SetWindowLongPtrW")]
    private static partial nint SetWindowLongPtr(nint hwnd, int index, nint newLong);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool SetLayeredWindowAttributes(nint hwnd, uint colorKey, byte alpha, uint flags);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool ShowWindow(nint hwnd, int command);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool SetForegroundWindow(nint hwnd);

    [LibraryImport("gdi32.dll")]
    private static partial nint CreateRectRgn(int left, int top, int right, int bottom);

    [LibraryImport("gdi32.dll")]
    private static partial nint CreateRoundRectRgn(int left, int top, int right, int bottom,
        int ellipseWidth, int ellipseHeight);

    [LibraryImport("gdi32.dll")]
    private static partial int CombineRgn(nint destination, nint source1, nint source2, int mode);

    [LibraryImport("gdi32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool DeleteObject(nint handle);

    [LibraryImport("user32.dll")]
    private static partial int SetWindowRgn(nint hwnd, nint region, [MarshalAs(UnmanagedType.Bool)] bool redraw);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool RedrawWindow(nint hwnd, nint updateRect, nint updateRegion, uint flags);

    private delegate bool EnumChildWindowsCallback(nint hwnd, nint parameter);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool EnumChildWindows(nint parent, EnumChildWindowsCallback callback, nint parameter);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetClassName(nint hwnd, StringBuilder className, int maxCount);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool GetWindowRect(nint hwnd, out NativeRect rect);

    [LibraryImport("user32.dll")]
    private static partial int GetWindowRgn(nint hwnd, nint region);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool SetWindowPos(nint hwnd, nint insertAfter, int x, int y,
        int width, int height, uint flags);


}
