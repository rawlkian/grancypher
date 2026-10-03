using System.Runtime.InteropServices;
using GranblueBrowser.Interop;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

internal static partial class Program
{
    private static int _exitCode = 1;
    private static Point _targetPoint;

    [STAThread]
    private static int Main(string[] args)
    {
        if (args.Contains("--thread-stall")) return RunThreadStallProbe();
        ApplicationConfiguration.Initialize();
        using var form = new Form { Text = "Grancypher mouse input probe", Width = 420, Height = 240, StartPosition = FormStartPosition.CenterScreen, TopMost = true };
        using var child = new MouseSurface { Dock = DockStyle.Fill };
        form.Controls.Add(child);
        var received = new List<string>();
        var bindings = new System.Collections.Concurrent.ConcurrentDictionary<string, byte>(
            new[] { "Mouse2", "Mouse4", "Mouse5", "Ctrl+Mouse4", "Mouse3" }.ToDictionary(x => x, _ => (byte)0));
        using var listener = new MouseShortcutListener(form.Handle, (gesture, _, _) =>
        {
            if (!bindings.ContainsKey(gesture)) return false;
            form.BeginInvoke(() => received.Add(gesture));
            return true;
        });
        form.Shown += async (_, _) =>
        {
            try
            {
                ActivateTestWindow(form);
                child.Focus();
                await Task.Delay(150);
                var cursor = Cursor.Position;
                try
                {
                    Cursor.Position = child.PointToScreen(new Point(60, 60));
                    _targetPoint = child.PointToScreen(new Point(60, 60));
                    await Task.Delay(60);
                    Console.WriteLine($"Target=0x{form.Handle:X}, hit root=0x{GetAncestor(WindowFromPoint(Cursor.Position), 2):X}, cursor={Cursor.Position}");
                    foreach (var (button, gesture) in new[] { (2, "Mouse2"), (4, "Mouse4"), (5, "Mouse5"), (3, "Mouse3") })
                    {
                        EnsureForeground(form);
                        Click(button);
                        await Task.Delay(80);
                        Assert(received.LastOrDefault() == gesture, $"Native {gesture} recognized");
                    }
                    Assert(received.Count == 4 && child.ButtonMessages == 0, "Bound down/up suppressed; exactly one callback per click");
                    EnsureForeground(form);
                    keybd_event(0xA2, 0x1D, 0, 0);
                    try
                    {
                        await Task.Delay(30);
                        Click(4);
                        await Task.Delay(80);
                    }
                    finally { keybd_event(0xA2, 0x1D, 2, 0); }
                    Assert(received.Last() == "Ctrl+Mouse4", "Ctrl modifier recorded through native hook: " + string.Join(", ", received));
                    bindings.Clear();
                    var before = child.ButtonMessages;
                    foreach (var button in new[] { 2, 3, 4, 5 })
                    {
                        EnsureForeground(form);
                        Click(button);
                        await Task.Delay(60);
                    }
                    Assert(child.ButtonMessages == before + 8 && received.Count == 5, "Unbound buttons retain native down/up messages");
                    using var other = new Form { Text = "Unrelated test window", Width = 300, Height = 180, TopMost = true };
                    using var otherChild = new MouseSurface { Dock = DockStyle.Fill };
                    other.Controls.Add(otherChild);
                    other.Show();
                    ActivateTestWindow(other);
                    await Task.Delay(100);
                    Cursor.Position = otherChild.PointToScreen(new Point(50, 50));
                    _targetPoint = otherChild.PointToScreen(new Point(50, 50));
                    await Task.Delay(60);
                    bindings.TryAdd("Mouse4", 0);
                    EnsureForeground(other);
                    Click(4);
                    await Task.Delay(80);
                    Assert(received.Count == 5 && otherChild.ButtonMessages == 2, "Other foreground windows unaffected");
                    other.Close();
                    ActivateTestWindow(form);
                    await Task.Delay(100);
                    Cursor.Position = child.PointToScreen(new Point(60, 60));
                    _targetPoint = child.PointToScreen(new Point(60, 60));
                    await Task.Delay(60);
                    listener.Dispose();
                    before = child.ButtonMessages;
                    EnsureForeground(form);
                    Click(4);
                    await Task.Delay(80);
                    Assert(child.ButtonMessages == before + 2, "Disposed hook releases mouse input");

                    using var view = new WebView2 { Dock = DockStyle.Fill };
                    form.Controls.Add(view);
                    view.BringToFront();
                    var profile = Path.Combine(Path.GetTempPath(), "Grancypher-MouseProbe-" + Guid.NewGuid().ToString("N"));
                    var environment = await CoreWebView2Environment.CreateAsync(userDataFolder: profile);
                    await view.EnsureCoreWebView2Async(environment);
                    view.CoreWebView2.Settings.AreDefaultContextMenusEnabled = false;
                    var navigated = new TaskCompletionSource();
                    view.CoreWebView2.NavigationCompleted += (_, _) => navigated.TrySetResult();
                    view.NavigateToString("<html><body style='height:100vh'>Mouse probe<script>window.clicks=0;addEventListener('mousedown',()=>window.clicks++);</script></body></html>");
                    await navigated.Task.WaitAsync(TimeSpan.FromSeconds(10));
                    var browserReceived = new List<string>();
                    using var browserListener = new MouseShortcutListener(form.Handle, (gesture, _, _) =>
                    {
                        if (!bindings.ContainsKey(gesture)) return false;
                        form.BeginInvoke(() => browserReceived.Add(gesture));
                        return true;
                    });
                    foreach (var gesture in new[] { "Mouse2", "Mouse4", "Mouse5" }) bindings.TryAdd(gesture, 0);
                    ActivateTestWindow(form);
                    view.Focus();
                    await Task.Delay(100);
                    Cursor.Position = view.PointToScreen(new Point(60, 60));
                    _targetPoint = view.PointToScreen(new Point(60, 60));
                    await Task.Delay(60);
                    foreach (var button in new[] { 2, 4, 5 })
                    {
                        EnsureForeground(form);
                        Click(button);
                        await Task.Delay(80);
                    }
                    Assert(browserReceived.SequenceEqual(new[] { "Mouse2", "Mouse4", "Mouse5" }),
                        "Right/Button 4/Button 5 captured over real WebView2");
                    Assert(await view.CoreWebView2.ExecuteScriptAsync("window.clicks") == "0",
                        "Bound native input never reaches WebView2 DOM");
                    bindings.Clear();
                    EnsureForeground(form);
                    Click(2);
                    await Task.Delay(80);
                    Assert(await view.CoreWebView2.ExecuteScriptAsync("window.clicks") == "1",
                        "Unbound right click reaches real WebView2");
                    Console.WriteLine("Isolated WebView2 profile: " + profile);
                }
                finally { Cursor.Position = cursor; }
                Assert(ShortcutService.Normalize("ctrl+Mouse Button 4") == "Ctrl+Mouse4", "Button 4 alias normalized");
                Assert(ShortcutService.Normalize("XButton2") == "Mouse5", "XButton2 alias normalized");
                Assert(ShortcutService.TryValidate([new() { Gesture = "Mouse2" }, new() { Gesture = "Mouse4" },
                    new() { Gesture = "Shift+Mouse5" }], out _), "Mouse gestures accepted by settings validation");
                Assert(!ShortcutService.TryValidate([new() { Gesture = "Mouse4" },
                    new() { Gesture = "Mouse Button 4" }], out _), "Alias collisions rejected");
                Assert(!ShortcutService.TryValidate([new() { Gesture = "Ctrl+Mouse4", Action = ShortcutActions.BossKey }], out _),
                    "Global keyboard-only boss key restriction preserved");
                Console.WriteLine("PASS: Native mouse shortcut integration");
                _exitCode = 0;
            }
            catch (Exception ex) { Console.Error.WriteLine(ex); }
            finally { form.Close(); }
        };
        Application.Run(form);
        return _exitCode;
    }

    private static void Assert(bool result, string message)
    {
        if (!result) throw new InvalidOperationException(message);
        Console.WriteLine("PASS: " + message);
    }
    private static void EnsureForeground(Form form)
    {
        if (GetForegroundWindow() != form.Handle)
            throw new InvalidOperationException("Test window lost focus; no mouse input injected.");
    }
    private static void ActivateTestWindow(Form form)
    {
        var foregroundThread = GetWindowThreadProcessId(GetForegroundWindow(), out _);
        var thread = GetCurrentThreadId();
        var attached = foregroundThread != thread && AttachThreadInput(thread, foregroundThread, true);
        try { form.Activate(); SetForegroundWindow(form.Handle); }
        finally { if (attached) AttachThreadInput(thread, foregroundThread, false); }
    }
    private static void Click(int button)
    {
        var (down, up, data) = button switch
        {
            2 => (0x0008u, 0x0010u, 0u),
            3 => (0x0020u, 0x0040u, 0u),
            4 => (0x0080u, 0x0100u, 1u),
            5 => (0x0080u, 0x0100u, 2u),
            _ => throw new ArgumentOutOfRangeException(nameof(button))
        };
        // Both halves belong to the same foreground test window.
        var desktop = SystemInformation.VirtualScreen;
        var inputs = new[] { new Input { Type = 0, Mouse = new() { Flags = 0xC001,
            X = (int)((_targetPoint.X - desktop.X) * 65535L / (desktop.Width - 1)),
            Y = (int)((_targetPoint.Y - desktop.Y) * 65535L / (desktop.Height - 1)) } },
            new Input { Type = 0, Mouse = new() { Flags = down, MouseData = data } },
            new Input { Type = 0, Mouse = new() { Flags = up, MouseData = data } } };
        if (SendInput(3, inputs, Marshal.SizeOf<Input>()) != 3)
            throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
    }
    private sealed class MouseSurface : Control
    {
        public int ButtonMessages;
        protected override void WndProc(ref Message message)
        {
            if (message.Msg is 0x0204 or 0x0205 or 0x0207 or 0x0208 or 0x020B or 0x020C) ButtonMessages++;
            base.WndProc(ref message);
        }
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct Input { public uint Type; public MouseInput Mouse; }
    [StructLayout(LayoutKind.Sequential)]
    private struct MouseInput
    {
        public int X, Y;
        public uint MouseData, Flags, Time;
        public nuint ExtraInfo;
    }
    [DllImport("user32.dll", SetLastError = true)]
    private static extern uint SendInput(uint count, Input[] inputs, int size);
    [DllImport("user32.dll")]
    private static extern nint GetForegroundWindow();
    [DllImport("user32.dll")]
    private static extern nint WindowFromPoint(Point point);
    [DllImport("user32.dll")]
    private static extern nint GetAncestor(nint window, uint flags);
    [DllImport("user32.dll")]
    private static extern bool SetForegroundWindow(nint window);
    [DllImport("user32.dll")]
    private static extern uint GetWindowThreadProcessId(nint window, out uint process);
    [DllImport("kernel32.dll")]
    private static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")]
    private static extern bool AttachThreadInput(uint first, uint second, bool attach);
    [DllImport("user32.dll")]
    private static extern void keybd_event(byte key, byte scan, uint flags, nuint extra);
}

namespace GranblueBrowser.Models
{
    public sealed class AppSettings { public List<ShortcutBindingEntry> ShortcutBindings { get; set; } = []; }
}
namespace GranblueBrowser.Services
{
    internal static class AppServices { public static void Log(string message) => Console.Error.WriteLine(message); }
}
