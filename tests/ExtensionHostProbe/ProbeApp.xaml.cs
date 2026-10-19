using System.Reflection;
using System.Text.Json;
using System.Runtime.InteropServices;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Web.WebView2.Core;

namespace ExtensionHostProbe;

public partial class App : GranblueBrowser.App
{
    private MainWindow? _window;
    protected override async void OnLaunched(LaunchActivatedEventArgs args)
    {
        try
        {
            if (!AppServices.ProfileName.StartsWith("codex-extension-host-") || !AppServices.ProfileName.EndsWith("-probe")) throw new Exception("An isolated --profile codex-extension-host-*-probe is required");
            if (Environment.GetCommandLineArgs().Contains("--native-zoom-probe")) { await RunNativeZoomProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--native-host-zoom-probe")) { await RunNativeHostZoomProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--code-cache-compatibility-probe")) { await RunCodeCacheCompatibilityProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--floating-bookmark-corners-probe")) { await RunFloatingBookmarkCornersProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--settings-loading-probe")) { await RunSettingsLoadingProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--page-scrollbars-probe")) { await RunPageScrollbarsProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--runtime-log-probe")) { await RunRuntimeLogProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--side-panel-probe")) { await RunSidePanelHostProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--solomonis-probe")) { await RunSolomonisHostProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--keyboard-focus-probe")) { await RunKeyboardFocusProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--crop-input-probe")) { await RunCropInputProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--renderer-failure-probe")) { await RunRendererFailureProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--cache-startup-probe")) { await RunCacheStartupProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--dpi-comparison-probe")) { await RunDpiComparisonProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--custom-cursor-probe")) { await RunCustomCursorProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--bookmarks-probe")) { await RunBookmarksHostProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--browser-dialog-bookmark-probe")) { await RunBrowserDialogBookmarkProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--bookmark-text-icons-probe")) { await RunBookmarkTextIconsProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--removed-feature-probe")) { await RunRemovedFeatureProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--menu-audio-probe")) { await RunSidebarMenuAudioProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--volume-probe")) { await RunVolumeHostProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--startup-update-probe")) { await RunStartupUpdateProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--icon-manager-probe")) { await RunIconManagerProbeAsync(); return; }
            if (Environment.GetCommandLineArgs().Contains("--sidebar-layout-probe")) { await RunSidebarLayoutProbeAsync(); return; }
            if(Environment.GetCommandLineArgs().Contains("--sidebar-probe")){await RunSidebarProbeAsync();return;}
            Directory.CreateDirectory(AppServices.ConfigurationDirectory);
            File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory,"settings.json"),JsonSerializer.Serialize(new AppSettings
            {HomeUrl="about:blank", ChromeExtensionsEnabled=true, LocalCacheEnabled=false, HighDpiOptimizationEnabled=false, CheckForUpdatesOnStartup=false}));
            await AppServices.InitializeAsync();
            _window = new MainWindow();
            _window.AppWindow.Show(false);
            var pane = Field<BrowserPane>(_window,"PrimaryBrowser");
            var view = (WebView2)pane.FindName("GameView");
            await Until(()=>Task.FromResult(view.CoreWebView2 is not null));
            var core=view.CoreWebView2;
            core.AddWebResourceRequestedFilter("http://game.granbluefantasy.jp/*",CoreWebView2WebResourceContext.All);
            core.WebResourceRequested+=(_,e)=>e.Response=core.Environment.CreateWebResourceResponse(
                new MemoryStream(System.Text.Encoding.UTF8.GetBytes("<html><body><div style='cursor:pointer'>Game control</div></body></html>")).AsRandomAccessStream(),200,"OK","Content-Type: text/html");
            await core.CallDevToolsProtocolMethodAsync("Runtime.enable","{}");
            core.GetDevToolsProtocolEventReceiver("Runtime.exceptionThrown").DevToolsProtocolEventReceived+=(_,e)=>Console.WriteLine("Page error: "+e.ParameterObjectAsJson);
            var source=Path.Combine(AppServices.ConfigurationDirectory,"fixture");Directory.CreateDirectory(source);
            File.WriteAllText(Path.Combine(source,"manifest.json"),"""
                {"manifest_version":3,"name":"Host icon fixture","version":"1.0","permissions":["tabs","storage"],"background":{"service_worker":"worker.js"},"action":{"default_popup":"popup.html"},"host_permissions":["http://game.granbluefantasy.jp/*"]}
                """);
            File.WriteAllText(Path.Combine(source,"worker.js"),"chrome.runtime.onMessage.addListener((m,s,reply)=>{if(m.probe){chrome.action.setBadgeText({text:'2'});chrome.action.setIcon({path:'icon.png'});reply({ok:true});}})");
            File.WriteAllBytes(Path.Combine(source,"icon.png"),Convert.FromBase64String("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+a3ioAAAAASUVORK5CYII="));
            File.WriteAllText(Path.Combine(source,"popup.html"),"<html><body style='margin:0'><div style='width:360px;max-height:540px;overflow:auto;background:black;color:white'><div style='height:900px'>Scrolled popup</div></div></body></html>");
            var entry=await AppServices.Extensions.AddAsync(core.Profile,source,new BrowserExtensionEntry{PinnedToToolbar=true});
            pane.Navigate("http://game.granbluefantasy.jp/#mypage");await Task.Delay(2000);
            var controllers=Field<System.Collections.IDictionary>(_window,"_extensionControllers");
            await Until(()=>Task.FromResult(controllers.Contains(entry.Id)));
            var controller=(WebView2)controllers[entry.Id]!.GetType().GetProperty("View")!.GetValue(controllers[entry.Id])!;
            await controller.CoreWebView2.ExecuteScriptAsync("chrome.runtime.sendMessage({probe:true})");
            await Task.Delay(2500);
            Console.WriteLine("Source: "+pane.CurrentUri);
            Console.WriteLine("Native tabs: "+await controller.CoreWebView2.ExecuteScriptAsync("chrome.tabs.query({}).then(t=>globalThis.probeTabs=t);"));
            await Task.Delay(250);
            Console.WriteLine(await controller.CoreWebView2.ExecuteScriptAsync("globalThis.probeTabs"));
            Console.WriteLine("Reader state: "+await controller.CoreWebView2.ExecuteScriptAsync("({busy:globalThis.__grancypherActionReading,source:globalThis.__grancypherActionSource})"));
            var buttons=Field<System.Collections.IDictionary>(_window,"_toolButtons");var button=(Button)buttons["extension:"+entry.Id]!;
            Console.WriteLine("Rendered tag: "+button.Tag);
            if(button.Tag is null)throw new Exception("Production toolbar never received dynamic state");
            var rendered=new Microsoft.UI.Xaml.Media.Imaging.RenderTargetBitmap();await rendered.RenderAsync(button);
            using(var reader=Windows.Storage.Streams.DataReader.FromBuffer(await rendered.GetPixelsAsync()))
            {
                var pixels=new byte[reader.UnconsumedBufferLength];reader.ReadBytes(pixels);
                var red=0;for(var p=0;p<pixels.Length;p+=4)if(pixels[p+2]>150&&pixels[p+1]<80&&pixels[p]<100&&pixels[p+3]>100)red++;
                if(red==0)throw new Exception("Badge is present in state but invisible in the actual toolbar");
                Console.WriteLine("PASS: production toolbar renders the red script-count badge (pixels="+red+")");
            }
            await (Task)typeof(MainWindow).GetMethod("OpenExtensionPageAsync",BindingFlags.NonPublic|BindingFlags.Instance)!.Invoke(_window,[entry,"popup.html",true,false])!;
            await Task.Delay(1200);
            var popupService=typeof(MainWindow).Assembly.GetType("GranblueBrowser.Services.BrowserPopupService")!;
            var windows=(System.Collections.IEnumerable)popupService.GetField("OpenWindows",BindingFlags.Static|BindingFlags.NonPublic)!.GetValue(null)!;
            foreach(Window popup in windows){var popupCore=(CoreWebView2)popup.GetType().GetProperty("WebView")!.GetValue(popup)!;Console.WriteLine("Popup geometry: "+await popupCore.ExecuteScriptAsync("({body:document.body.getBoundingClientRect().height,inner:innerHeight,ratio:devicePixelRatio})"));if(await popupCore.ExecuteScriptAsync("Math.abs(innerHeight-document.body.getBoundingClientRect().height)<=1")!="true")throw new Exception("Production popup leaves blank space below its content");}
            popupService.GetMethod("CloseExtensionWindows")!.Invoke(null,[entry.ExtensionId]);
            var tm=await AppServices.Extensions.AddAsync(core.Profile,@"D:\Tampermonkey",new BrowserExtensionEntry{PinnedToToolbar=true,AllowUserScripts=true});
            await Until(()=>Task.FromResult(controllers.Contains(tm.Id)));
            var tmCode="// ==UserScript==\n// @name Host popup menu probe\n// @namespace grancypher-test\n// @version 1\n// @match http://game.granbluefantasy.jp/*\n// @grant GM_registerMenuCommand\n// ==/UserScript==\nGM_registerMenuCommand('Host control panel',()=>{});";
            await (Task<JsonElement>)typeof(MainWindow).GetMethod("ExecuteExtensionAsync",BindingFlags.NonPublic|BindingFlags.Instance)!.Invoke(_window,[tm,"chrome.runtime.sendMessage({method:'saveScript',origin:'options',uuid:'new-user-script',new_script:true,reload:false,code:"+JsonSerializer.Serialize(tmCode)+"})"])!;
            await Task.Delay(700);core.Reload();await Task.Delay(1500);
            await (Task)typeof(MainWindow).GetMethod("OpenExtensionActionAsync",BindingFlags.NonPublic|BindingFlags.Instance)!.Invoke(_window,[tm])!;
            await Task.Delay(4000);
            foreach(Window popup in windows)
            {
                if(!(bool)popup.GetType().GetProperty("IsExtensionPopup")!.GetValue(popup)!)continue;
                var popupCore=(CoreWebView2)popup.GetType().GetProperty("WebView")!.GetValue(popup)!;
                Console.WriteLine("TM geometry: "+await popupCore.ExecuteScriptAsync("({url:location.href,body:document.body.getBoundingClientRect().toJSON(),inner:innerHeight,menu:document.body.textContent.includes('Host control panel')})"));
                if(!(bool)popup.GetType().GetField("_popupShown",BindingFlags.NonPublic|BindingFlags.Instance)!.GetValue(popup)!)throw new Exception("Real Tampermonkey popup never becomes visible");
                if(await popupCore.ExecuteScriptAsync("document.body.textContent.includes('Host control panel')")!="true")throw new Exception("User-script menu is missing from the visible Tampermonkey popup");
                Console.WriteLine("PASS: real Tampermonkey popup becomes visible with its active script control menu on HTTP");
            }
            popupService.GetMethod("CloseExtensionWindows")!.Invoke(null,[tm.ExtensionId]);
            foreach(Window popup in windows.Cast<Window>().ToArray())popup.Close();
            using var settings=JsonDocument.Parse(File.ReadAllText(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"Grancypher","Profiles","Default","settings.json")));
            var crxSource=settings.RootElement.GetProperty("Extensions").EnumerateArray().First(e=>e.GetProperty("Name").GetString()!.Contains("CrxMouse")).GetProperty("FolderPath").GetString()!;
            var crx=await AppServices.Extensions.AddAsync(core.Profile,crxSource,new BrowserExtensionEntry{PinnedToToolbar=true});
            await Until(()=>Task.FromResult(controllers.Contains(crx.Id)));
            var crxController=(WebView2)controllers[crx.Id]!.GetType().GetProperty("View")!.GetValue(controllers[crx.Id])!;
            await Until(async()=>await crxController.CoreWebView2.ExecuteScriptAsync("chrome.storage.sync.get('normal').then(v=>globalThis.probeNormalReady=!!v.normal);globalThis.probeNormalReady===true") == "true");
            await crxController.CoreWebView2.ExecuteScriptAsync("(async()=>{const n=(await chrome.storage.sync.get('normal')).normal;await chrome.storage.sync.set({optedin:true,optInModalCompleted:true,normal:{...n,cursorimg:chrome.runtime.getURL('image/cursors/watermelon/32.png')}});})()");
            await Task.Delay(1000);core.Reload();await Task.Delay(2000);
            Console.WriteLine("Crx production cursor: "+await core.ExecuteScriptAsync("({body:document.body.style.cursor,control:getComputedStyle(document.querySelector('div')).cursor,styles:[...document.querySelectorAll('style')].map(s=>s.textContent.slice(0,90))})"));
            await Until(()=>Task.FromResult(Field<nint>(Field<WebViewCursorBridge>(pane,"_extensionCursorBridge"),"_cursor")!=0));
            var cursorBridge=Field<WebViewCursorBridge>(pane,"_extensionCursorBridge");
            var nativeCursor=Field<nint>(cursorBridge,"_cursor");
            Console.WriteLine("Native custom cursor handle: "+nativeCursor);
            if(nativeCursor==0)throw new Exception("CrxMouse selection did not produce a native WinUI cursor");
            foreach(Window popup in windows.Cast<Window>().ToArray())popup.Close();
            _window.AppWindow.Show();
            ((Microsoft.UI.Windowing.OverlappedPresenter)_window.AppWindow.Presenter).IsAlwaysOnTop=true;
            _window.Activate();
            SetForegroundWindow(WinRT.Interop.WindowNative.GetWindowHandle(_window));
            await Task.Delay(300);
            var owner=WinRT.Interop.WindowNative.GetWindowHandle(_window);
            var origin=view.TransformToVisual(view.XamlRoot.Content).TransformPoint(new Windows.Foundation.Point(view.ActualWidth/2,view.ActualHeight/2));
            var scale=GranblueBrowser.Interop.WindowInterop.GetDpiScale(owner);
            var target=new Point{X=(int)(origin.X*scale),Y=(int)(origin.Y*scale)};
            ClientToScreen(owner,ref target);
            Console.WriteLine($"Cursor display target owner={owner}, foreground={GetForegroundWindow()}, hit={GetAncestor(WindowFromPoint(target),2)}, x={target.X}, y={target.Y}");
            if(GetAncestor(WindowFromPoint(target),2)!=owner)throw new Exception("Cursor display probe refused: another window covers the test page");
            GetCursorPos(out var previousPoint);
            try
            {
                if((GetAsyncKeyState(1)&0x8000)!=0||(GetAsyncKeyState(2)&0x8000)!=0)throw new Exception("Cursor display probe refused: a mouse button is held");
                var move=new MouseInputRecord{Mouse=new MouseInput{X=(int)Math.Round((target.X-GetSystemMetrics(76))*65535d/(GetSystemMetrics(78)-1)),Y=(int)Math.Round((target.Y-GetSystemMetrics(77))*65535d/(GetSystemMetrics(79)-1)),Flags=0x8001|0x4000}};
                if(SendInput(1,[move],Marshal.SizeOf<MouseInputRecord>())!=1)throw new Exception("Cursor movement was not delivered to the test page");
                await Task.Delay(350);
                var cursorInfo=new CursorInfo{Size=Marshal.SizeOf<CursorInfo>()};
                if(!GetCursorInfo(ref cursorInfo))throw new Exception("Cannot inspect displayed Windows cursor");
                Console.WriteLine($"Actual pointer x={cursorInfo.Position.X}, y={cursorInfo.Position.Y}, hit={GetAncestor(WindowFromPoint(cursorInfo.Position),2)}");
                if(GetAncestor(WindowFromPoint(cursorInfo.Position),2)!=owner)throw new Exception("Cursor display probe interrupted: pointer left the test page");
                Console.WriteLine("Displayed cursor="+cursorInfo.Cursor+", WinUI cursor="+Field<Microsoft.UI.Input.InputCursor>(cursorBridge,"_inputCursor").GetType().Name);
                Console.WriteLine("Cursor bridge inside="+Field<bool>(cursorBridge,"_inside")+", owner="+Field<nint>(cursorBridge,"_owner")+", protected="+typeof(UIElement).GetProperty("ProtectedCursor",BindingFlags.NonPublic|BindingFlags.Instance)!.GetValue(view)?.GetType().Name+", root scale="+view.XamlRoot.RasterizationScale);
                var selectedPixels=CursorPixels(nativeCursor);
                if(!CursorPixels(cursorInfo.Cursor).SequenceEqual(selectedPixels))throw new Exception("Displayed Windows cursor does not match the selected CrxMouse image");
                Console.WriteLine("PASS: actual Windows pointer pixels match the selected CrxMouse cursor");
                Console.WriteLine("Previous cursor="+typeof(WebViewCursorBridge).GetField("_previousCursor",BindingFlags.Instance|BindingFlags.NonPublic)!.GetValue(cursorBridge)?.GetType().Name);
                await crxController.CoreWebView2.ExecuteScriptAsync("(async()=>{const n=(await chrome.storage.sync.get('normal')).normal;await chrome.storage.sync.set({normal:{...n,cursorimg:''}});})()");
                await Until(()=>Task.FromResult(Field<nint>(cursorBridge,"_cursor")==0));
                await Task.Delay(200);
                cursorInfo.Size=Marshal.SizeOf<CursorInfo>();
                var cursorRead=GetCursorInfo(ref cursorInfo);
                Console.WriteLine($"Cancelled cursor read={cursorRead}, error={Marshal.GetLastWin32Error()}, size={cursorInfo.Size}, handle={cursorInfo.Cursor}, flags={cursorInfo.Flags}, bridge inside={Field<bool>(cursorBridge,"_inside")}, protected={typeof(UIElement).GetProperty("ProtectedCursor",BindingFlags.NonPublic|BindingFlags.Instance)!.GetValue(view)?.GetType().Name}");
                if(!cursorRead||cursorInfo.Cursor==0)throw new Exception("Cancelled cursor leaves no valid Windows pointer");
                if(CursorPixels(cursorInfo.Cursor).SequenceEqual(selectedPixels))throw new Exception("Cancelled image remains displayed under a stationary pointer");
                Console.WriteLine("PASS: cancelling the selection restores the actual stationary Windows pointer");
                await crxController.CoreWebView2.ExecuteScriptAsync("(async()=>{const n=(await chrome.storage.sync.get('normal')).normal;await chrome.storage.sync.set({normal:{...n,cursorimg:chrome.runtime.getURL('image/cursors/watermelon/32.png')}});})()");
                await Until(()=>Task.FromResult(Field<nint>(cursorBridge,"_cursor")!=0));
            }
            finally
            {
                GetCursorPos(out var currentPoint);
                if(GetAncestor(WindowFromPoint(currentPoint),2)==owner)SetCursorPos(previousPoint.X,previousPoint.Y);
                ((Microsoft.UI.Windowing.OverlappedPresenter)_window.AppWindow.Presenter).IsAlwaysOnTop=false;
            }
            await (Task)typeof(MainWindow).GetMethod("OpenExtensionPageAsync",BindingFlags.NonPublic|BindingFlags.Instance)!.Invoke(_window,[crx,"popup.html",true,false])!;
            await Task.Delay(1500);
            foreach(Window popup in windows)
            {
                await Until(()=>Task.FromResult((bool)popup.GetType().GetField("_popupShown",BindingFlags.NonPublic|BindingFlags.Instance)!.GetValue(popup)!));
                var popupCore=(CoreWebView2)popup.GetType().GetProperty("WebView")!.GetValue(popup)!;
                Console.WriteLine("Crx geometry: "+await popupCore.ExecuteScriptAsync("({body:document.body.getBoundingClientRect().height,panel:document.querySelector('.crx-popup').getBoundingClientRect().height,inner:innerHeight})"));
                if(await popupCore.ExecuteScriptAsync("Math.abs(innerHeight-document.querySelector('.crx-popup').getBoundingClientRect().height)<=1")!="true")throw new Exception("Real CrxMouse popup leaves blank space");
                Console.WriteLine("PASS: real CrxMouse window viewport matches its visible popup content");
            }
            popupService.GetMethod("CloseExtensionWindows")!.Invoke(null,[crx.ExtensionId]);
            await crxController.CoreWebView2.ExecuteScriptAsync("(async()=>{const n=(await chrome.storage.sync.get('normal')).normal;await chrome.storage.sync.set({normal:{...n,cursorimg:''}});})()");
            await Until(()=>Task.FromResult(Field<nint>(cursorBridge,"_cursor")==0));
            Console.WriteLine("PASS: clearing CrxMouse selection releases the native cursor");
        }
        catch(Exception e){Console.Error.WriteLine(e);Environment.ExitCode=1;}
        finally
        {
            _window?.Close();
            // The SDK's native Application.Exit crashes after this two-pane
            // probe. Capture teardown is asserted before closing the window;
            // terminate the isolated test process without exercising that API.
            if (Environment.GetCommandLineArgs().Contains("--volume-probe")) Environment.Exit(Environment.ExitCode);
            else Exit();
        }
    }
    private static T Field<T>(object owner,string name)=>(T)owner.GetType().GetField(name,BindingFlags.Instance|BindingFlags.NonPublic)!.GetValue(owner)!;
    private static async Task Until(Func<Task<bool>> predicate){for(var i=0;i<100;i++){if(await predicate())return;await Task.Delay(100);}throw new TimeoutException();}
    private static byte[] CursorPixels(nint cursor)
    {
        if(!GetIconInfo(cursor,out var info))throw new Exception("Cursor has no bitmap");
        try
        {
            var pixels=new byte[32*32*4];
            if(GetBitmapBits(info.Color,pixels.Length,pixels)!=pixels.Length)throw new Exception("Displayed cursor bitmap is not the selected 32px image");
            return pixels;
        }
        finally{DeleteObject(info.Color);DeleteObject(info.Mask);}
    }
    [StructLayout(LayoutKind.Sequential)] private struct Point{public int X,Y;}
    [StructLayout(LayoutKind.Sequential)] private struct CursorInfo{public int Size,Flags;public nint Cursor;public Point Position;}
    [StructLayout(LayoutKind.Sequential)] private struct IconInfo{public int IsIcon;public uint X,Y;public nint Mask,Color;}
    [StructLayout(LayoutKind.Sequential)] private struct MouseInput{public int X,Y;public uint Data,Flags,Time;public nuint Extra;}
    [StructLayout(LayoutKind.Sequential)] private struct MouseInputRecord{public uint Type;public MouseInput Mouse;}
    [DllImport("user32.dll")] private static extern uint SendInput(uint count,MouseInputRecord[] inputs,int size);
    [DllImport("user32.dll")] private static extern int GetSystemMetrics(int index);
    [DllImport("user32.dll")] private static extern short GetAsyncKeyState(int key);
    [DllImport("user32.dll",SetLastError=true)] private static extern bool GetCursorInfo(ref CursorInfo info);
    [DllImport("user32.dll")] private static extern bool GetIconInfo(nint cursor,out IconInfo info);
    [DllImport("gdi32.dll")] private static extern int GetBitmapBits(nint bitmap,int size,byte[] pixels);
    [DllImport("gdi32.dll")] private static extern bool DeleteObject(nint bitmap);
    [DllImport("user32.dll")] private static extern nint GetForegroundWindow();
    [DllImport("user32.dll")] private static extern bool SetForegroundWindow(nint window);
    [DllImport("user32.dll")] private static extern bool GetCursorPos(out Point point);
    [DllImport("user32.dll")] private static extern bool SetCursorPos(int x,int y);
    [DllImport("user32.dll")] private static extern bool ClientToScreen(nint window,ref Point point);
    [DllImport("user32.dll")] private static extern nint WindowFromPoint(Point point);
    [DllImport("user32.dll")] private static extern nint GetAncestor(nint window,uint flags);
}
