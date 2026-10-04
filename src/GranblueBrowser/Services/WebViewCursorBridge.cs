using System.Runtime.InteropServices;
using System.Reflection;
using Microsoft.UI.Input;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Windows.Graphics.Imaging;
using Windows.Storage.Streams;

namespace GranblueBrowser.Services;

internal sealed class WebViewCursorBridge
{
    private nint _cursor;
    private string _image = "";
    private int _hotspotX, _hotspotY;
    private int _revision;
    private bool _inside;
    private InputCursor? _inputCursor;
    private InputCursor? _previousCursor;
    private static readonly PropertyInfo CursorProperty = typeof(UIElement).GetProperty("ProtectedCursor", BindingFlags.Instance | BindingFlags.NonPublic)!;
    private readonly WebView2 _view;
    private readonly nint _owner;
    private readonly DispatcherTimer _refresh;
    private readonly HookCallback _cursorHook;
    private readonly Dictionary<uint, nint> _hooks = [];
    private readonly object _cursorGate = new();
    private nint _desiredCursor;
    private ScreenBounds? _bounds;
    private sealed record ScreenBounds(int Left, int Top, int Right, int Bottom);

    public WebViewCursorBridge(WebView2 view, nint owner)
    {
        _view = view; _owner = owner;
        _cursorHook = OnWindowMessage;
        _refresh = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(30) };
        _refresh.Tick += (_, _) => Apply();
        view.AddHandler(UIElement.PointerEnteredEvent, new PointerEventHandler((_, _) => Apply()), true);
        view.AddHandler(UIElement.PointerMovedEvent, new PointerEventHandler((_, args) =>
        {
            Apply();
            // WebView2's own cursor update can follow the routed pointer event.
            view.DispatcherQueue.TryEnqueue(Apply);
        }), true);
        view.AddHandler(UIElement.PointerExitedEvent, new PointerEventHandler((_, _) => Restore()), true);
        view.Unloaded += (_, _) => { lock (_cursorGate) _desiredCursor = 0; Restore(); Release(); _image = ""; _revision++; };
    }

    public async Task SetImageAsync(string image, int hotspotX = 0, int hotspotY = 0)
    {
        if (_image == image && _hotspotX == hotspotX && _hotspotY == hotspotY) return;
        _image = image;
        _hotspotX = hotspotX; _hotspotY = hotspotY;
        var revision = ++_revision;
        nint cursor = 0;
        try
        {
            if (image.Length <= 262144 && image.StartsWith("data:image/", StringComparison.Ordinal))
            {
                using var stream = new InMemoryRandomAccessStream();
                using var writer = new DataWriter(stream);
                writer.WriteBytes(Convert.FromBase64String(image[(image.IndexOf(',') + 1)..]));
                await writer.StoreAsync(); stream.Seek(0);
                var decoder = await BitmapDecoder.CreateAsync(stream);
                if (decoder.PixelWidth is > 0 and <= 256 && decoder.PixelHeight is > 0 and <= 256)
                {
                    var pixels = await decoder.GetPixelDataAsync(BitmapPixelFormat.Bgra8, BitmapAlphaMode.Premultiplied,
                        new BitmapTransform(), ExifOrientationMode.IgnoreExifOrientation, ColorManagementMode.DoNotColorManage);
                    cursor = CreateCursor((int)decoder.PixelWidth, (int)decoder.PixelHeight, pixels.DetachPixelData(), hotspotX, hotspotY);
                }
            }
        }
        catch (Exception ex)
        {
            // A bad or unsupported image must release the previous custom cursor.
            AppServices.Debug($"Cursor image decode failed: {ex.Message}");
        }
        if (revision != _revision) { if (cursor != 0) DestroyCursor(cursor); return; }
        lock (_cursorGate) _desiredCursor = cursor;
        Restore();
        Release(); _cursor = cursor;
        if (cursor != 0)
        {
            _inputCursor = FromHandle(cursor);
            _refresh.Start();
        }
        Apply();
    }

    private void Apply()
    {
        if (_cursor == 0) { _refresh.Stop(); return; }
        if (!_refresh.IsEnabled) _refresh.Start();
        // Keep WinUI's later fallback-to-arrow update from replacing the image.
        // Hit-test the actual window, including when it has not been activated.
        if (_owner == 0 || _view.XamlRoot is not { } root || !GetCursorPos(out var point) ||
            GetAncestor(WindowFromPoint(point), 2) != _owner) { Restore(); return; }
        if (!ScreenToClient(_owner, ref point)) return;
        var origin = _view.TransformToVisual(root.Content).TransformPoint(new Windows.Foundation.Point());
        var scale = GranblueBrowser.Interop.WindowInterop.GetDpiScale(_owner);
        var x = point.X / scale - origin.X; var y = point.Y / scale - origin.Y;
        var screenOrigin = new NativePoint { X = (int)Math.Round(origin.X * scale), Y = (int)Math.Round(origin.Y * scale) };
        ClientToScreen(_owner, ref screenOrigin);
        Volatile.Write(ref _bounds, new ScreenBounds(screenOrigin.X, screenOrigin.Y,
            screenOrigin.X + (int)Math.Round(_view.ActualWidth * scale), screenOrigin.Y + (int)Math.Round(_view.ActualHeight * scale)));
        if (x >= 0 && y >= 0 && x < _view.ActualWidth && y < _view.ActualHeight)
        {
            var window = WindowFromPoint(new NativePoint { X = screenOrigin.X + (int)Math.Round(x * scale), Y = screenOrigin.Y + (int)Math.Round(y * scale) });
            var thread = GetWindowThreadProcessId(window, out _);
            if (thread != 0 && !_hooks.ContainsKey(thread))
            {
                var hook = SetWindowsHookEx(12, _cursorHook, 0, thread);
                if (hook != 0) _hooks[thread] = hook;
            }
            if (!_inside) _previousCursor = CursorProperty.GetValue(_view) as InputSystemCursor
                ?? InputSystemCursor.Create(InputSystemCursorShape.Arrow);
            _inside = true;
            // WinUI owns the composition surface's cursor. Set its InputCursor,
            // rather than a USER32 cursor that WinUI replaces on the next move.
            CursorProperty.SetValue(_view, _inputCursor);
            // Composition WebView2 may retain its native arrow even after the
            // XAML property changes. Apply the same cursor to the UI thread too.
            SetCursor(_cursor);
            // Refresh on the composition input window's own cursor queue as well.
            // This is asynchronous so a busy input thread cannot stall XAML layout.
            SendNotifyMessage(window, 0x20, window, new nint(1 | (0x200 << 16)));
        }
        else Restore();
    }
    private void Restore()
    {
        if (!_inside) return;
        _inside = false;
        // WebView2 can close a system cursor when replacing it. Create a fresh
        // fallback instead of reinstalling that previously captured object.
        CursorProperty.SetValue(_view, InputSystemCursor.Create(InputSystemCursorShape.Arrow));
        _previousCursor = null;
        if (GetCursorPos(out var point) && GetAncestor(WindowFromPoint(point), 2) == _owner)
        {
            var window = WindowFromPoint(point);
            // XAML's input site may use another thread. Ask that window to
            // refresh its cursor too, including under a stationary pointer.
            SendMessageTimeout(window, 0x20, window, new nint(1 | (0x200 << 16)), 2, 50, out _);
            SetCursor(LoadCursor(0, new nint(32512)));
        }
    }
    private void Release()
    {
        // Drop our reference instead of closing a cursor that WinUI's input
        // source may still reference. Its COM lifetime owns the copied bitmap.
        _inputCursor = null;
        if (_cursor != 0) { DestroyCursor(_cursor); _cursor = 0; }
        _refresh.Stop();
        if (_desiredCursor == 0)
        {
            foreach (var hook in _hooks.Values) UnhookWindowsHookEx(hook);
            _hooks.Clear();
        }
    }

    private nint OnWindowMessage(int code, nint wParam, nint lParam)
    {
        var result = CallNextHookEx(0, code, wParam, lParam);
        if (code < 0) return result;
        var message = Marshal.PtrToStructure<WindowMessage>(lParam);
        if (message.Message is not (0x20 or 0x200 or 0x245)) return result;
        var bounds = Volatile.Read(ref _bounds);
        if (bounds is null || !GetCursorPos(out var point) || point.X < bounds.Left || point.X >= bounds.Right ||
            point.Y < bounds.Top || point.Y >= bounds.Bottom || GetAncestor(WindowFromPoint(point), 2) != _owner) return result;
        // Execute on the input window's own thread, after its default handler.
        // WinUI's input site can have a different cursor queue from the UI thread.
        lock (_cursorGate) SetCursor(_desiredCursor != 0 ? _desiredCursor : LoadCursor(0, new nint(32512)));
        return result;
    }

    private static unsafe InputCursor FromHandle(nint cursor)
    {
        const string className = "Microsoft.UI.Input.InputCursor";
        Marshal.ThrowExceptionForHR(WindowsCreateString(className, className.Length, out var name));
        nint factory = 0, result = 0;
        try
        {
            var iid = new Guid("ac6f5065-90c4-46ce-beb7-05e138e54117");
            Marshal.ThrowExceptionForHR(RoGetActivationFactory(name, ref iid, out factory));
            var create = (delegate* unmanaged[Stdcall]<nint, nint, nint*, int>)(*(nint**)factory)[6];
            Marshal.ThrowExceptionForHR(create(factory, cursor, &result));
            return WinRT.MarshalInterface<InputCursor>.FromAbi(result);
        }
        finally
        {
            if (result != 0) Marshal.Release(result);
            if (factory != 0) Marshal.Release(factory);
            WindowsDeleteString(name);
        }
    }

    internal static nint CreateCursor(int width, int height, byte[] pixels, int hotspotX = 0, int hotspotY = 0)
    {
        var info = new BitmapInfo { Size = 40, Width = width, Height = -height, Planes = 1, BitCount = 32 };
        var color = CreateDIBSection(0, ref info, 0, out var bits, 0, 0);
        var mask = CreateBitmap(width, height, 1, 1, 0);
        try
        {
            if (color == 0 || mask == 0) return 0;
            Marshal.Copy(pixels, 0, bits, pixels.Length);
            var icon = new IconInfo { Color = color, Mask = mask,
                HotspotX = (uint)Math.Clamp(hotspotX, 0, width - 1), HotspotY = (uint)Math.Clamp(hotspotY, 0, height - 1) };
            return CreateIconIndirect(ref icon);
        }
        finally { if (color != 0) DeleteObject(color); if (mask != 0) DeleteObject(mask); }
    }

    [StructLayout(LayoutKind.Sequential)] private struct BitmapInfo
    {
        public uint Size; public int Width, Height; public ushort Planes, BitCount;
        public uint Compression, SizeImage; public int XPelsPerMeter, YPelsPerMeter; public uint Used, Important;
        public uint Color;
    }
    [StructLayout(LayoutKind.Sequential)] private struct IconInfo
    {
        public int IsIcon; public uint HotspotX, HotspotY; public nint Mask, Color;
    }
    [DllImport("gdi32.dll")] private static extern nint CreateDIBSection(nint dc, ref BitmapInfo info, uint usage, out nint bits, nint section, uint offset);
    [DllImport("gdi32.dll")] private static extern nint CreateBitmap(int width, int height, uint planes, uint bits, nint pixels);
    [DllImport("gdi32.dll")] private static extern bool DeleteObject(nint value);
    [DllImport("user32.dll")] private static extern nint CreateIconIndirect(ref IconInfo info);
    [DllImport("user32.dll")] private static extern bool DestroyCursor(nint cursor);
    [DllImport("user32.dll")] private static extern nint SetCursor(nint cursor);
    [DllImport("user32.dll")] private static extern nint LoadCursor(nint instance, nint resource);
    [DllImport("user32.dll")] private static extern nint SendMessageTimeout(nint window, uint message, nint wParam, nint lParam, uint flags, uint timeout, out nint result);
    [DllImport("user32.dll")] private static extern bool SendNotifyMessage(nint window, uint message, nint wParam, nint lParam);
    [StructLayout(LayoutKind.Sequential)] private struct NativePoint { public int X, Y; }
    [DllImport("user32.dll")] private static extern bool GetCursorPos(out NativePoint point);
    [DllImport("user32.dll")] private static extern bool ScreenToClient(nint window, ref NativePoint point);
    [DllImport("user32.dll")] private static extern bool ClientToScreen(nint window, ref NativePoint point);
    [DllImport("user32.dll")] private static extern nint WindowFromPoint(NativePoint point);
    [DllImport("user32.dll")] private static extern nint GetAncestor(nint window, uint flags);
    [DllImport("combase.dll", CharSet=CharSet.Unicode)] private static extern int WindowsCreateString(string value, int length, out nint name);
    [DllImport("combase.dll")] private static extern int WindowsDeleteString(nint name);
    [DllImport("combase.dll")] private static extern int RoGetActivationFactory(nint name, ref Guid iid, out nint factory);
    private delegate nint HookCallback(int code, nint wParam, nint lParam);
    [StructLayout(LayoutKind.Sequential)] private struct WindowMessage { public nint Result, LParam, WParam; public uint Message; public nint Window; }
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint window, out uint process);
    [DllImport("user32.dll")] private static extern nint SetWindowsHookEx(int type, HookCallback callback, nint module, uint thread);
    [DllImport("user32.dll")] private static extern bool UnhookWindowsHookEx(nint hook);
    [DllImport("user32.dll")] private static extern nint CallNextHookEx(nint hook, int code, nint wParam, nint lParam);
}
