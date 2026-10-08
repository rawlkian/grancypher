using System.Runtime.InteropServices;
using GranblueBrowser.Interop;

namespace ExtensionHostProbe;

internal static class NativeDialogLayerProbe
{
    private delegate nint WindowProcedure(nint hwnd, uint message, nint wParam, nint lParam);
    private static readonly WindowProcedure Procedure = DefWindowProc;
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct WindowClass
    {
        public uint Style;
        public WindowProcedure Procedure;
        public int ClassExtra, WindowExtra;
        public nint Instance, Icon, Cursor, Background;
        public string? MenuName;
        public string ClassName;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct WindowMessage
    {
        public nint Window;
        public uint Message;
        public nuint WParam;
        public nint LParam;
        public uint Time;
        public int X, Y;
        public uint Private;
    }

    internal static async Task RunAsync()
    {
        var instance = GetModuleHandle(null);
        var nativeClass = new WindowClass { Procedure = Procedure, Instance = instance, ClassName = "Chrome_WidgetWin_1" };
        if (RegisterClass(ref nativeClass) == 0) throw new Exception("Native fixture class registration failed: " + Marshal.GetLastWin32Error());
        // An independent owner avoids registering a second controller on the production window.
        var owner = CreateWindowEx(0, "STATIC", "Layer owner fixture", 0x80000000, 0, 0, 2, 2, 0, 0, instance, 0);
        ShowWindow(owner, 4);
        var child = CreateWindowEx(0, "STATIC", "Embedded fixture", 0x40000000, 0, 0, 2, 2, owner, 0, instance, 0);
        var popup = CreateWindowEx(0, nativeClass.ClassName, "Account prompt fixture", 0x80000000, 0, 0, 2, 2, child, 0, instance, 0);
        var unrelated = CreateWindowEx(0, nativeClass.ClassName, "Unrelated browser fixture", 0x80000000, 0, 0, 2, 2, 0, 0, instance, 0);
        var pinned = CreateWindowEx(8, nativeClass.ClassName, "Already pinned fixture", 0x80000000, 0, 0, 2, 2, owner, 0, instance, 0);
        if (owner == 0 || child == 0 || popup == 0 || unrelated == 0 || pinned == 0) throw new Exception("Native layer fixture failed: " + Marshal.GetLastWin32Error());
        bool Topmost(nint window) => (GetWindowLongPtr(window, -20).ToInt64() & 8) != 0;
        void Check(bool value, string message) { if (!value) throw new Exception(message); Console.WriteLine("PASS: " + message); }
        try
        {
            using var layer = new SidebarMenuLayerController(owner);
            ShowWindow(popup, 4); ShowWindow(unrelated, 4); ShowWindow(pinned, 4);
            await Task.Delay(300);
            Check(Topmost(popup), "Chromium prompt owned through an embedded view is raised");
            Check(!Topmost(unrelated), "unrelated Chromium window is left unchanged");
            ShowWindow(popup, 0); ShowWindow(pinned, 0);
            await Task.Delay(300);
            Check(!Topmost(popup) && Topmost(pinned), "closing native prompts restores their original pinning state");
            ShowWindow(popup, 4); await Task.Delay(300);
            var workerOwner = CreateWindowEx(0, "STATIC", "Thread layer owner", 0x80000000, 0, 0, 2, 2, 0, 0, instance, 0);
            ShowWindow(workerOwner, 4);
            using var workerLayer = new SidebarMenuLayerController(workerOwner);
            using var releaseWorker = new ManualResetEventSlim();
            var workerWindow = new TaskCompletionSource<nint>(TaskCreationOptions.RunContinuationsAsynchronously);
            var worker = Task.Run(() =>
            {
                var window = CreateWindowEx(0, nativeClass.ClassName, "Other thread prompt", 0x80000000, 0, 0, 2, 2, workerOwner, 0, instance, 0);
                if (window == 0) { workerWindow.SetException(new Exception("Worker window creation failed: " + Marshal.GetLastWin32Error())); return; }
                try
                {
                    ShowWindow(window, 4);
                    // Emit the same accessibility event as a browser-owned prompt explicitly.
                    NotifyWinEvent(0x8002, window, 0, 0);
                    workerWindow.SetResult(window);
                    // SetWindowPos sends messages to the owning thread; keep it responsive.
                    while (!releaseWorker.IsSet)
                    {
                        while (PeekMessage(out var message, 0, 0, 0, 1))
                            DispatchMessage(ref message);
                        Thread.Sleep(10);
                    }
                }
                finally { DestroyWindow(window); }
            });
            try
            {
                var window = await workerWindow.Task;
                var raised = (Dictionary<nint, bool>)typeof(SidebarMenuLayerController).GetField("_raised", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)!.GetValue(workerLayer)!;
                bool AboveOwner()
                {
                    for (var current = GetWindow(workerOwner, 3); current != 0; current = GetWindow(current, 3))
                        if (current == window) return true;
                    return false;
                }
                for (var i = 0; i < 30 && !(raised.ContainsKey(window) && AboveOwner()); i++) await Task.Delay(100);
                Check(window != 0 && raised.ContainsKey(window) && AboveOwner(), "native prompts outside the XAML UI thread are observed and displayed above their owner");
            }
            finally { releaseWorker.Set(); await worker; workerLayer.Dispose(); DestroyWindow(workerOwner); }
            layer.Dispose();
            Check(!Topmost(popup), "disposing the layer controller restores a still-open prompt");
        }
        finally
        {
            DestroyWindow(popup); DestroyWindow(unrelated); DestroyWindow(pinned); DestroyWindow(child); DestroyWindow(owner);
        }
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)] private static extern ushort RegisterClass(ref WindowClass windowClass);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] private static extern nint GetModuleHandle(string? name);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)] private static extern nint CreateWindowEx(uint exStyle, string className, string title, uint style, int x, int y, int width, int height, nint owner, nint menu, nint instance, nint parameter);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern nint DefWindowProc(nint window, uint message, nint wParam, nint lParam);
    [DllImport("user32.dll")] private static extern bool ShowWindow(nint window, int command);
    [DllImport("user32.dll")] private static extern bool DestroyWindow(nint window);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")] private static extern nint GetWindowLongPtr(nint window, int index);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern bool PeekMessage(out WindowMessage message, nint window, uint min, uint max, uint remove);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern nint DispatchMessage(ref WindowMessage message);
    [DllImport("user32.dll")] private static extern void NotifyWinEvent(uint kind, nint window, int objectId, int childId);
    [DllImport("user32.dll")] private static extern nint GetWindow(nint window, uint command);
}
