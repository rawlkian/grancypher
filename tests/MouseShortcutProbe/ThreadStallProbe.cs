using System.ComponentModel;
using System.Diagnostics;
using System.Reflection;
using System.Runtime.InteropServices;
using GranblueBrowser.Interop;

internal static partial class Program
{
    private static int RunThreadStallProbe()
    {
        try
        {
            using var main = new MouseShortcutListener(0, (_, _, _) => false);
            using var settings = new MouseShortcutListener(0, (_, _, _) => false);
            foreach (var listener in new[] { main, settings })
            {
                var threadId = (uint)typeof(MouseShortcutListener).GetField("_threadId", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(listener)!;
                Assert(threadId != GetCurrentThreadId(), "Production mouse hook is installed on a dedicated thread");
                using var received = new ManualResetEventSlim();
                MessageObserver callback = (code, message, data) =>
                {
                    if (code >= 0 && Marshal.PtrToStructure<ProbeMessage>(data).Id == 0x8001) received.Set();
                    return CallNextHookEx(0, code, message, data);
                };
                // Observe real messages removed by the production hook thread's
                // pump. This does not inject mouse input or affect the desktop.
                var observer = SetWindowsHookEx(3, callback, 0, threadId);
                if (observer == 0) throw new Win32Exception(Marshal.GetLastWin32Error());
                try
                {
                    using var start = new ManualResetEventSlim();
                    var post = Task.Run(() =>
                    {
                        start.Wait();
                        Thread.Sleep(20);
                        if (!PostThreadMessage(threadId, 0x8001, 0, 0))
                            throw new Win32Exception(Marshal.GetLastWin32Error());
                    });
                    var watch = Stopwatch.StartNew();
                    start.Set();
                    // Intentionally block the caller without pumping UI messages.
                    Assert(received.Wait(500), $"Mouse hook message pump remains responsive while UI is blocked ({watch.ElapsedMilliseconds} ms)");
                    post.GetAwaiter().GetResult();
                }
                finally { UnhookWindowsHookEx(observer); GC.KeepAlive(callback); }
            }
            settings.Dispose();
            main.Dispose();
            Assert(main.IsDisposed && settings.IsDisposed, "Both listeners stop without requiring a UI message pump");
            foreach (var listener in new[] { main, settings })
                Assert(!((Thread)typeof(MouseShortcutListener).GetField("_thread", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(listener)!).IsAlive,
                    "Disposing the listener releases its dedicated thread");
            Console.WriteLine("PASS: Dedicated mouse hook thread regression; no desktop input injected.");
            return 0;
        }
        catch (Exception ex) { Console.Error.WriteLine(ex); return 1; }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct ProbeMessage
    {
        public nint Window;
        public uint Id;
        public nuint WParam;
        public nint LParam;
        public uint Time;
        public Point Position;
        public uint Private;
    }
    private delegate nint MessageObserver(int code, nuint message, nint data);
    [DllImport("user32.dll", SetLastError = true)]
    private static extern nint SetWindowsHookEx(int id, MessageObserver callback, nint module, uint thread);
    [DllImport("user32.dll")]
    private static extern bool UnhookWindowsHookEx(nint hook);
    [DllImport("user32.dll")]
    private static extern nint CallNextHookEx(nint hook, int code, nuint message, nint data);
    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool PostThreadMessage(uint thread, uint message, nuint wParam, nint lParam);
}
