using System.Reflection;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Web.WebView2.Core;
using System.Runtime.InteropServices.WindowsRuntime;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunCustomCursorProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        { HomeUrl = "about:blank", ChromeExtensionsEnabled = true, CheckForUpdatesOnStartup = false, LocalCacheEnabled = false }));
        await AppServices.InitializeAsync();
        _window = new MainWindow(); _window.AppWindow.Show(false);
        var pane = Field<BrowserPane>(_window, "PrimaryBrowser");
        var view = (WebView2)pane.FindName("GameView");
        await Until(() => Task.FromResult(view.CoreWebView2 is not null));
        var core = view.CoreWebView2;
        const string address = "https://cursor-fixture.example.test/";
        core.AddWebResourceRequestedFilter(address + "*", CoreWebView2WebResourceContext.All);
        core.WebResourceRequested += (_, args) => args.Response = core.Environment.CreateWebResourceResponse(
            new MemoryStream(System.Text.Encoding.UTF8.GetBytes("<html><body style='cursor:default'><div id='normal'>Normal cursor</div><button id='pointer' style='cursor:pointer'>Pointer cursor</button></body></html>")).AsRandomAccessStream(),
            200, "OK", "Content-Type: text/html");
        // Read only the extension's source path, never its browser data or settings.
        using var userSettings = JsonDocument.Parse(File.ReadAllText(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Grancypher", "Profiles", "Default", "settings.json")));
        var source = userSettings.RootElement.GetProperty("Extensions").EnumerateArray()
            .First(entry => entry.GetProperty("ExtensionId").GetString() == "ogdlpmhglpejoiomcodnpjnfgcpmgale").GetProperty("FolderPath").GetString()!;
        var entry = await AppServices.Extensions.AddAsync(core.Profile, source, new BrowserExtensionEntry { PinnedToToolbar = true });
        if (!File.Exists(entry.IconPath) || !entry.IconPath.StartsWith(source + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
            throw new Exception("Root-relative manifest icon did not resolve inside the extension");
        Console.WriteLine("PASS: real Custom Cursor root-relative icon resolves inside its source directory");
        var execute = typeof(MainWindow).GetMethod("ExecuteExtensionAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
        Task<JsonElement> Extension(string expression) => (Task<JsonElement>)execute.Invoke(_window, [entry, expression])!;
        var normal = "data:image/png;base64," + Convert.ToBase64String(File.ReadAllBytes(Path.Combine(source, "assets", "icons", "icon32.png")));
        var pointer = "data:image/png;base64," + Convert.ToBase64String(File.ReadAllBytes(Path.Combine(source, "assets", "icons", "icon128.png")));
        var selected = JsonSerializer.Serialize(new { cursor = new { path = normal, offsetSizeX = 3, offsetSizeY = 4 }, pointer = new { path = pointer, offsetSizeX = 7, offsetSizeY = 9 }, isAnimated = false });
        await Extension("chrome.storage.local.set({selected:" + selected + "})");
        pane.Navigate(address);
        await Until(async () => await core.ExecuteScriptAsync("!!document.getElementById('custom-cursor')") == "true");
        var bridge = Field<WebViewCursorBridge>(pane, "_extensionCursorBridge");
        await Until(() => Task.FromResult(Field<nint>(bridge, "_cursor") != 0 && Field<string>(bridge, "_image") == normal));
        if (Field<int>(bridge, "_hotspotX") != 3 || Field<int>(bridge, "_hotspotY") != 4) throw new Exception("Normal hotspot lost");
        Console.WriteLine("PASS: real extension content script produces a native cursor with its selected hotspot");
        _window.AppWindow.Show();
        ((Microsoft.UI.Windowing.OverlappedPresenter)_window.AppWindow.Presenter).IsAlwaysOnTop = true;
        _window.Activate();
        var owner = WinRT.Interop.WindowNative.GetWindowHandle(_window);
        SetForegroundWindow(owner);
        await Task.Delay(250);
        var origin = view.TransformToVisual(view.XamlRoot.Content).TransformPoint(new Windows.Foundation.Point(view.ActualWidth / 2, view.ActualHeight / 2));
        var scale = view.XamlRoot.RasterizationScale;
        var target = new Point { X = (int)(origin.X * scale), Y = (int)(origin.Y * scale) };
        ClientToScreen(owner, ref target);
        if (GetAncestor(WindowFromPoint(target), 2) != owner || (GetAsyncKeyState(1) & 0x8000) != 0)
            throw new Exception("Cursor display test refused: the page is covered or a mouse button is held");
        GetCursorPos(out var previousPoint);
        try
        {
            var move = new MouseInputRecord { Mouse = new MouseInput
            {
                X = (int)Math.Round((target.X - GetSystemMetrics(76)) * 65535d / (GetSystemMetrics(78) - 1)),
                Y = (int)Math.Round((target.Y - GetSystemMetrics(77)) * 65535d / (GetSystemMetrics(79) - 1)), Flags = 0xC001
            } };
            if (SendInput(1, [move], System.Runtime.InteropServices.Marshal.SizeOf<MouseInputRecord>()) != 1) throw new Exception("Cursor movement was not delivered");
            await Task.Delay(350);
            await Until(() =>
            {
                var info = new CursorInfo { Size = System.Runtime.InteropServices.Marshal.SizeOf<CursorInfo>() };
                if (!GetCursorInfo(ref info)) return Task.FromResult(false);
                if (GetAncestor(WindowFromPoint(info.Position), 2) != owner) throw new Exception("Cursor display test interrupted: pointer left the fixture window");
                return Task.FromResult(CursorPixels(info.Cursor).SequenceEqual(CursorPixels(Field<nint>(bridge, "_cursor"))));
            });
            Console.WriteLine("PASS: Windows actually displays the Custom Cursor bitmap above the production WebView");
        }
        finally { SetCursorPos(previousPoint.X, previousPoint.Y); }
        await core.ExecuteScriptAsync("const b=document.getElementById('pointer');b.dispatchEvent(new MouseEvent('mouseover',{bubbles:true}));b.dispatchEvent(new PointerEvent('pointerover',{bubbles:true}));");
        await Until(() => Task.FromResult(Field<string>(bridge, "_image") == pointer && Field<nint>(bridge, "_cursor") != 0));
        if (Field<int>(bridge, "_hotspotX") != 7 || Field<int>(bridge, "_hotspotY") != 9) throw new Exception("Pointer hotspot lost");
        Console.WriteLine("PASS: hover selects the pointer image and hotspot instead of forcing one cursor everywhere");
        await Extension("(async()=>{await chrome.storage.local.set({selected:null});const tab=(await chrome.tabs.query({})).find(t=>t.url===" + JsonSerializer.Serialize(address) + ");await chrome.tabs.sendMessage(tab.id,{action:'clear'});})()");
        await Until(() => Task.FromResult(Field<nint>(bridge, "_cursor") == 0));
        Console.WriteLine("PASS: disabling the real extension cursor restores the native cursor without reloading");
        await core.ExecuteScriptAsync("document.getElementById('pointer').style.cursor='url(' + " + JsonSerializer.Serialize(normal) + " + ') 2 6, pointer';");
        await Until(() => Task.FromResult(Field<string>(bridge, "_image") == normal && Field<int>(bridge, "_hotspotY") == 6));
        Console.WriteLine("PASS: generic CSS cursor bridge works independently of extension identity or storage schema");
        var revision = Field<int>(bridge, "_revision");
        await Task.Delay(500);
        if (Field<int>(bridge, "_revision") != revision) throw new Exception("Unchanged CSS cursor is recreated repeatedly");
        await core.ExecuteScriptAsync("document.getElementById('pointer').style.cursor='url(data:image/png;base64,broken),url(' + " + JsonSerializer.Serialize(normal) + " + ') 5.2 8.1, pointer';");
        await Until(() => Task.FromResult(Field<string>(bridge, "_image") == normal && Field<int>(bridge, "_hotspotX") == 5 && Field<int>(bridge, "_hotspotY") == 8));
        Console.WriteLine("PASS: invalid first images fall back in CSS order and fractional hotspots are retained");
        var svg = "data:image/svg+xml;base64," + Convert.ToBase64String(System.Text.Encoding.UTF8.GetBytes("<svg xmlns='http://www.w3.org/2000/svg' width='24' height='24'><rect width='24' height='24' fill='red'/></svg>"));
        await core.ExecuteScriptAsync("document.getElementById('pointer').style.cursor='url(' + " + JsonSerializer.Serialize(svg) + " + ') 1 2, pointer';");
        await core.ExecuteScriptAsync("document.getElementById('pointer').dispatchEvent(new PointerEvent('pointerover',{bubbles:true}));");
        await Until(() => Task.FromResult(Field<nint>(bridge, "_cursor") != 0 && Field<int>(bridge, "_hotspotX") == 1 && Field<int>(bridge, "_hotspotY") == 2));
        Console.WriteLine("PASS: standard SVG cursor images are rendered through the same generic bridge");
        var childHtml = "<html><body style='cursor:url(" + normal + ") 9 10,auto'>Child frame</body></html>";
        await core.ExecuteScriptAsync("(()=>{const f=document.createElement('iframe');f.id='cursor-frame';f.srcdoc=" + JsonSerializer.Serialize(childHtml) + ";document.body.append(f);})()");
        await Until(async () => await core.ExecuteScriptAsync("!!document.getElementById('cursor-frame')?.contentWindow.__grancypherPageCursor") == "true");
        await core.ExecuteScriptAsync("(()=>{const f=document.getElementById('cursor-frame');f.dispatchEvent(new PointerEvent('pointerover',{bubbles:true}));f.contentDocument.body.dispatchEvent(new f.contentWindow.PointerEvent('pointerover',{bubbles:true}));})()");
        await Until(() => Task.FromResult(Field<int>(bridge, "_hotspotX") == 9 && Field<int>(bridge, "_hotspotY") == 10));
        await Task.Delay(400);
        if (Field<int>(bridge, "_hotspotX") != 9) throw new Exception("Parent frame polling replaced the child cursor");
        await core.ExecuteScriptAsync("document.getElementById('pointer').dispatchEvent(new PointerEvent('pointerover',{bubbles:true}));");
        await Until(() => Task.FromResult(Field<int>(bridge, "_hotspotX") == 1 && Field<int>(bridge, "_hotspotY") == 2));
        Console.WriteLine("PASS: child frames and returning to the parent use the same generic cursor bridge");
        core.Reload();
        await Until(() => Task.FromResult(Field<nint>(bridge, "_cursor") == 0));
        Console.WriteLine("PASS: unchanged cursor is cached and navigation clears the previous cursor");
        var popupService = typeof(MainWindow).Assembly.GetType("GranblueBrowser.Services.BrowserPopupService")!;
        var windows = (System.Collections.IEnumerable)popupService.GetField("OpenWindows", BindingFlags.Static | BindingFlags.NonPublic)!.GetValue(null)!;
        foreach (Window popup in windows.Cast<Window>().ToArray()) popup.Close();
        Console.WriteLine("All Custom Cursor checks passed.");
    }
}
