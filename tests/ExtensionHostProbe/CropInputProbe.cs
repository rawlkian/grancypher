using System.Runtime.InteropServices;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Web.WebView2.Core;
using Windows.Graphics;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunCropInputProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        {
            HomeUrl = "about:blank", CheckForUpdatesOnStartup = false, LocalCacheEnabled = false,
            CacheDirectory = Path.Combine(AppServices.ConfigurationDirectory, "InputCache"),
            ChromeExtensionsEnabled = false, PrimaryBrowserZoom = 1.3, WindowWidth = 1100, WindowHeight = 700
        }));
        await AppServices.InitializeAsync();
        _window = new MainWindow();
        _window.Activate();
        var owner = WinRT.Interop.WindowNative.GetWindowHandle(_window);
        ((Microsoft.UI.Windowing.OverlappedPresenter)_window.AppWindow.Presenter).IsAlwaysOnTop = true;
        SetForegroundWindow(owner);
        var pane = Field<BrowserPane>(_window, "PrimaryBrowser");
        var view = (WebView2)pane.FindName("GameView");
        await Until(() => Task.FromResult(view.CoreWebView2 is not null));
        var core = view.CoreWebView2;
        const string address = "https://game.granbluefantasy.jp/crop-input-fixture";
        const string moduleAddress = "https://prd-game-a-granbluefantasy.akamaized.net/assets/1791424018/js/lib/locallib.js";
        var arguments = Environment.GetCommandLineArgs();
        var engineArgument = Array.IndexOf(arguments, "--createjs-path");
        var engine = engineArgument >= 0 ? File.ReadAllText(arguments[engineArgument + 1]) : null;
        var touchArgument = Array.IndexOf(arguments, "--touch-module-path");
        var touchModule = File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "game-touch-model.js"));
        if (touchArgument >= 0)
        {
            var source = File.ReadAllText(arguments[touchArgument + 1]);
            var start = source.IndexOf("define('util/touch'", StringComparison.Ordinal);
            if (start < 0) throw new Exception("No util/touch module in supplied file");
            var end = source.IndexOf("\ndefine(", start, StringComparison.Ordinal);
            touchModule = end < 0 ? source[start..] : source[start..end];
        }
        var dependency = File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "game-touch-dependency.js"));
        core.AddWebResourceRequestedFilter(address + "*", CoreWebView2WebResourceContext.All);
        core.AddWebResourceRequestedFilter(moduleAddress, CoreWebView2WebResourceContext.All);
        core.WebResourceRequested += (_, args) => args.Response = core.Environment.CreateWebResourceResponse(
            new MemoryStream(System.Text.Encoding.UTF8.GetBytes(args.Request.Uri.EndsWith("/engine.js")
                ? engine ?? "" : args.Request.Uri.EndsWith("/dependency.js") ? dependency
                : args.Request.Uri == moduleAddress ? touchModule : """
                <!doctype html><style>body{margin:0;background:#140f12}#wrapper{width:320px}
                canvas{display:block;width:320px;height:220px;background:#398bb5}</style>
                <div id="mobage-game-container"><div id="wrapper"><canvas id="map" width="640" height="440"></canvas></div></div>
                <script>window.hits=[];window.engineHits=[];window.define=module=>window.createjs=module;</script>
                <script src="crop-input-fixture/engine.js"></script>
                <script src="crop-input-fixture/dependency.js"></script>
                <script src="https://prd-game-a-granbluefantasy.akamaized.net/assets/1791424018/js/lib/locallib.js"></script>
                <script>if(window.createjs){
                    createjs.Config.setPixelRatio(2);createjs.Config.setUseShell(false);
                    window.stage=new createjs.Stage(map);
                    const shape=new createjs.Shape();shape.graphics.beginFill('#398bb5').drawRect(0,0,640,440);
                    shape.addEventListener('click',e=>engineHits.push(e.stageX));stage.addChild(shape);stage.update();
                    // Exercise the real desktop-to-touch path, including its bounds guard.
                    createjs.Touch.enable(stage);
                }
                window.touchHits=[];
                map.addEventListener('touchstart',e=>touchHits.push(e.changedTouches[0].pageX));
                map.addEventListener('mousedown', e => {
                    const r=map.getBoundingClientRect();
                    hits.push({clientX:e.clientX,canvasX:(e.clientX-r.left)*map.width/r.width});
                });</script>
                """)).AsRandomAccessStream(), 200, "OK", "Content-Type: text/html");
        pane.Navigate(address);
        await Until(async () => await core.ExecuteScriptAsync("!!document.getElementById('map')") == "true");
        await Task.Delay(1200);
        if (NativeBrowserZoom.IsEnabled)
        {
            var expectedDpr = (view.XamlRoot.RasterizationScale * 1.3).ToString(System.Globalization.CultureInfo.InvariantCulture);
            await Until(async () => await core.ExecuteScriptAsync($"Math.abs(devicePixelRatio-{expectedDpr})<.02&&getComputedStyle(document.documentElement).zoom==='1'&&!window.__grancypherInputBoundary&&!window.__grancypherZoom") == "true");
            if (GameInputBoundaryService.IsRegistered(core)) throw new Exception("Native crop probe must not use the map response patch");
            Console.WriteLine("Native zoom: CSS zoom=1; no AMD or response boundary patch");
        }
        Console.WriteLine($"Runtime={core.Environment.BrowserVersionString}; native DPI={view.XamlRoot.RasterizationScale}; page zoom=1.3");
        if (engine is not null && await core.ExecuteScriptAsync("!!window.stage") != "true") throw new Exception("Engine fixture not initialized");
        GetCursorPos(out var previous);
        try
        {
            foreach (var enabled in new[] { true, false })
            foreach (var gameZoom in new[] { 1d, 1.5d })
            {
                AppServices.Settings.Current.HighDpiOptimizationEnabled = enabled;
                await core.ExecuteScriptAsync($"document.getElementById('mobage-game-container').style.zoom='{gameZoom.ToString(System.Globalization.CultureInfo.InvariantCulture)}'");
                await Task.Delay(800);
                await pane.ReapplyGameCropAsync();
                var size = await PageCustomizationService.ReapplyAsync(core) ?? throw new Exception("No game width");
                var scale = view.XamlRoot.RasterizationScale;
                var fitted = _window.AppWindow.Size.Width + (int)Math.Round((size.ContentWidth - size.ViewportWidth) * view.ActualWidth / size.ViewportWidth * scale);
                foreach (var extra in new[] { 0, 32 })
                {
                    _window.AppWindow.Resize(new SizeInt32(fitted + extra, _window.AppWindow.Size.Height));
                    await Task.Delay(800);
                    foreach (var fraction in new[] { .5, .75, .9, .98 })
                    {
                        await core.ExecuteScriptAsync("hits=[];engineHits=[];touchHits=[]");
                        using var rect = JsonDocument.Parse(await core.ExecuteScriptAsync("document.getElementById('map').getBoundingClientRect().toJSON()"));
                        var viewport = double.Parse(await core.ExecuteScriptAsync("innerWidth"), System.Globalization.CultureInfo.InvariantCulture);
                        var x = rect.RootElement.GetProperty("width").GetDouble() * fraction;
                        var y = rect.RootElement.GetProperty("height").GetDouble() * .5;
                        var origin = view.TransformToVisual(view.XamlRoot.Content).TransformPoint(new Windows.Foundation.Point());
                        var target = new Point { X = (int)Math.Round((origin.X + x * view.ActualWidth / viewport) * scale),
                            Y = (int)Math.Round((origin.Y + y * view.ActualWidth / viewport) * scale) };
                        ClientToScreen(owner, ref target);
                        if (GetAncestor(WindowFromPoint(target), 2) != owner || (GetAsyncKeyState(1) & 0x8000) != 0)
                            throw new Exception("Input probe refused: target covered or mouse button held");
                        var move = new MouseInputRecord { Mouse = new MouseInput {
                            X = (int)Math.Round((target.X - GetSystemMetrics(76)) * 65535d / (GetSystemMetrics(78) - 1)),
                            Y = (int)Math.Round((target.Y - GetSystemMetrics(77)) * 65535d / (GetSystemMetrics(79) - 1)), Flags = 0xC001 } };
                        if (SendInput(1, [move], Marshal.SizeOf<MouseInputRecord>()) != 1) throw new Exception("Move failed");
                        await Task.Delay(60);
                        try
                        {
                            if (SendInput(1, [new MouseInputRecord { Mouse = new MouseInput { Flags = 2 } }], Marshal.SizeOf<MouseInputRecord>()) != 1)
                                throw new Exception("Press failed");
                        }
                        finally { SendInput(1, [new MouseInputRecord { Mouse = new MouseInput { Flags = 4 } }], Marshal.SizeOf<MouseInputRecord>()); }
                        await Task.Delay(120);
                        using var hits = JsonDocument.Parse(await core.ExecuteScriptAsync("hits"));
                        if (hits.RootElement.GetArrayLength() != 1 || Math.Abs(hits.RootElement[0].GetProperty("canvasX").GetDouble() - 640 * fraction) > 5)
                            throw new Exception($"Missing/wrong canvas hit: optimization={enabled}, gameZoom={gameZoom}, extra={extra}, x={fraction}: {hits.RootElement}");
                        if (await core.ExecuteScriptAsync("touchHits.length") != "1")
                            throw new Exception($"Desktop-to-touch bridge rejected input at x={fraction}");
                        if (engine is not null)
                        {
                            using var engineHits = JsonDocument.Parse(await core.ExecuteScriptAsync("engineHits"));
                            if (engineHits.RootElement.GetArrayLength() != 1 || Math.Abs(engineHits.RootElement[0].GetDouble() - 640 * fraction) > 5)
                                throw new Exception($"Engine hit failed at x={fraction}: {engineHits.RootElement}; " + await core.ExecuteScriptAsync("({mouseX:stage.mouseX,mouseY:stage.mouseY,inBounds:stage.mouseInBounds,bounds:stage.getChildAt(0).getBounds(),under:!!stage.getObjectUnderPoint(stage.mouseX,stage.mouseY),rect:map.getBoundingClientRect().toJSON()})"));
                        }
                    }
                    Console.WriteLine($"PASS: native canvas clicks at 50/75/90/98%; optimization={enabled}, gameZoom={gameZoom}, extra={extra}px");
                }
            }
        }
        finally { SetCursorPos(previous.X, previous.Y); }
        Console.WriteLine("PASS: production WinUI host desktop-to-touch input and crop probe; live-map content and other monitor DPI still require verification.");
    }
}
