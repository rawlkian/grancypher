using System.Reflection;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Web.WebView2.Core;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunSidebarProbeAsync()
    {
        var settingsPath=Path.Combine(AppServices.ConfigurationDirectory,"settings.json");
        var first=!File.Exists(settingsPath);
        var userData=Environment.GetCommandLineArgs().Contains("--user-data-probe");
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        if(first)File.WriteAllText(settingsPath,JsonSerializer.Serialize(new AppSettings{HomeUrl="about:blank",ChromeExtensionsEnabled=true,LocalCacheEnabled=false,HighDpiOptimizationEnabled=false,CheckForUpdatesOnStartup=false,WindowWidth=567,WindowHeight=1091,SidebarWidth=40}));
        await AppServices.InitializeAsync();
        DebugLogService.Enable(AppServices.ConfigurationDirectory);
        _window=new MainWindow();_window.AppWindow.Show(false);
        var pane=Field<BrowserPane>(_window,"PrimaryBrowser");
        var view=(WebView2)pane.FindName("GameView");
        await Until(()=>Task.FromResult(view.CoreWebView2 is not null));
        var core=view.CoreWebView2;
        core.AddWebResourceRequestedFilter("https://game.granbluefantasy.jp/*",CoreWebView2WebResourceContext.All);
        core.AddWebResourceRequestedFilter("https://example.test/*",CoreWebView2WebResourceContext.All);
        core.WebResourceRequested+=(_,e)=>e.Response=core.Environment.CreateWebResourceResponse(new MemoryStream(System.Text.Encoding.UTF8.GetBytes("<!doctype html><html><body>Isolated sidebar test</body></html>")).AsRandomAccessStream(),200,"OK","Content-Type: text/html");
        BrowserExtensionEntry tm;
        if(first)tm=await AppServices.Extensions.AddAsync(core.Profile,@"D:\Tampermonkey",new BrowserExtensionEntry{PinnedToToolbar=true,AllowUserScripts=true});
        else
        {
            tm=AppServices.Settings.Current.Extensions.Single(x=>x.Name.Contains("Tampermonkey"));
            await Until(()=>Task.FromResult(tm.IsLoaded));
        }
        var controllers=Field<System.Collections.IDictionary>(_window,"_extensionControllers");
        await Until(()=>Task.FromResult(controllers.Contains(tm.Id)));
        var controller=(WebView2)controllers[tm.Id]!.GetType().GetProperty("View")!.GetValue(controllers[tm.Id])!;
        await controller.CoreWebView2.CallDevToolsProtocolMethodAsync("Runtime.enable","{}");
        controller.CoreWebView2.GetDevToolsProtocolEventReceiver("Runtime.consoleAPICalled").DevToolsProtocolEventReceived+=(_,e)=>Console.WriteLine("Controller console: "+e.ParameterObjectAsJson);
        controller.CoreWebView2.GetDevToolsProtocolEventReceiver("Runtime.exceptionThrown").DevToolsProtocolEventReceived+=(_,e)=>Console.WriteLine("Controller error: "+e.ParameterObjectAsJson);
        if(first)
        {
            var code="// ==UserScript==\n// @name Sidebar script count probe\n// @namespace grancypher-sidebar-test\n// @version 1\n// @match https://game.granbluefantasy.jp/*\n// @grant GM_registerMenuCommand\n// ==/UserScript==\nGM_registerMenuCommand('Sidebar control panel',()=>{});document.documentElement.dataset.sidebarScript='running';";
            await (Task<JsonElement>)typeof(MainWindow).GetMethod("ExecuteExtensionAsync",BindingFlags.NonPublic|BindingFlags.Instance)!.Invoke(_window,[tm,"chrome.runtime.sendMessage({method:'saveScript',origin:'options',uuid:'new-user-script',new_script:true,reload:false,code:"+JsonSerializer.Serialize(code)+"})"])!;
        }
        pane.Navigate("https://game.granbluefantasy.jp/#mypage");await Task.Delay(3000);
        var popupService=typeof(MainWindow).Assembly.GetType("GranblueBrowser.Services.BrowserPopupService")!;
        var windows=(System.Collections.IEnumerable)popupService.GetField("OpenWindows",BindingFlags.Static|BindingFlags.NonPublic)!.GetValue(null)!;
        foreach(Window popup in windows.Cast<Window>().ToArray())popup.Close();
        Console.WriteLine("Phase="+(first?"new install":"new process restore")+", script running="+await core.ExecuteScriptAsync("document.documentElement.dataset.sidebarScript==='running'"));
        Console.WriteLine("Controller read state="+await controller.CoreWebView2.ExecuteScriptAsync("({busy:globalThis.__grancypherActionReading,hasBridge:typeof __grancypherActionToken==='string'})"));
        var buttons=Field<System.Collections.IDictionary>(_window,"_toolButtons");
        var button=(Button)buttons["extension:"+tm.Id]!;
        var clicks=0;button.Click+=(_,_)=>{clicks++;Console.WriteLine("ACTUAL toolbar Click event fired");};
        _window.AppWindow.Show();((Microsoft.UI.Windowing.OverlappedPresenter)_window.AppWindow.Presenter).IsAlwaysOnTop=true;
        _window.Activate();SetForegroundWindow(WinRT.Interop.WindowNative.GetWindowHandle(_window));await Task.Delay(500);
        var owner=WinRT.Interop.WindowNative.GetWindowHandle(_window);
        var desktops=(ISidebarVirtualDesktopManager)new SidebarVirtualDesktopManager();
        desktops.GetWindowDesktopId(GetForegroundWindow(),out var desktop);
        desktops.MoveWindowToDesktop(owner,ref desktop);
        var work=Microsoft.UI.Windowing.DisplayArea.GetFromWindowId(_window.AppWindow.Id,Microsoft.UI.Windowing.DisplayAreaFallback.Nearest).WorkArea;
        _window.AppWindow.Move(new Windows.Graphics.PointInt32(work.X+24,work.Y+24));
        _window.AppWindow.Resize(new Windows.Graphics.SizeInt32(Math.Min(567,work.Width-48),Math.Min(900,work.Height-48)));
        _window.AppWindow.MoveInZOrderAtTop();await Task.Delay(200);
        var position=button.TransformToVisual(button.XamlRoot.Content).TransformPoint(new Windows.Foundation.Point(button.ActualWidth/2,button.ActualHeight/2));
        var point=new Point{X=(int)Math.Round(position.X*button.XamlRoot.RasterizationScale),Y=(int)Math.Round(position.Y*button.XamlRoot.RasterizationScale)};
        ClientToScreen(owner,ref point);
        Console.WriteLine("Toolbar click target: "+point.X+","+point.Y+", bounds="+button.ActualWidth+","+button.ActualHeight+", foreground="+GetForegroundWindow()+", owner="+owner+", visibility="+button.Visibility);
        Console.WriteLine("Hit test="+string.Join(",",Microsoft.UI.Xaml.Media.VisualTreeHelper.FindElementsInHostCoordinates(position,button.XamlRoot.Content).Select(x=>x.GetType().Name+":"+(x is FrameworkElement f?f.Name:""))));
        if(GetAncestor(WindowFromPoint(point),2)!=owner||(GetAsyncKeyState(1)&0x8000)!=0)throw new Exception("Refused toolbar mouse probe: target is covered or a button is held");
        GetCursorPos(out var oldPosition);
        try
        {
            for(var cycle=0;cycle<3;cycle++)
            {
            ((Microsoft.UI.Windowing.OverlappedPresenter)_window.AppWindow.Presenter).IsAlwaysOnTop=cycle!=1;
            _window.Activate();_window.AppWindow.MoveInZOrderAtTop();await Task.Delay(200);
            var move=new MouseInputRecord{Mouse=new MouseInput{X=(int)Math.Round((point.X-GetSystemMetrics(76))*65535d/(GetSystemMetrics(78)-1)),Y=(int)Math.Round((point.Y-GetSystemMetrics(77))*65535d/(GetSystemMetrics(79)-1)),Flags=0xC001}};
            Console.WriteLine("Move sent="+SendInput(1,[move],System.Runtime.InteropServices.Marshal.SizeOf<MouseInputRecord>()));
            await Task.Delay(50);
            GetCursorPos(out var moved);Console.WriteLine("Actual move point="+moved.X+","+moved.Y+", foreground="+GetForegroundWindow()+", native hit="+SidebarSendMessage(owner,0x84,0,(nint)((moved.Y<<16)|(moved.X&65535))));
            if(GetAncestor(WindowFromPoint(moved),2)!=owner||Math.Abs(moved.X-point.X)>2||Math.Abs(moved.Y-point.Y)>2)throw new Exception("Toolbar mouse probe was interrupted");
            Console.WriteLine("Down sent="+SendInput(1,[new MouseInputRecord{Mouse=new MouseInput{Flags=2}}],System.Runtime.InteropServices.Marshal.SizeOf<MouseInputRecord>()));
            await Task.Delay(100);
            Console.WriteLine("Up sent="+SendInput(1,[new MouseInputRecord{Mouse=new MouseInput{Flags=4}}],System.Runtime.InteropServices.Marshal.SizeOf<MouseInputRecord>()));
            await Task.Delay(2000);
            Console.WriteLine("Native click count="+clicks);
            var popups=windows.Cast<Window>().Where(w=>(bool)w.GetType().GetProperty("IsExtensionPopup")!.GetValue(w)!).ToArray();
            Console.WriteLine("Actual action popup count="+popups.Length);
            foreach(var popup in popups)Console.WriteLine("Actual action popup shown="+popup.GetType().GetField("_popupShown",BindingFlags.NonPublic|BindingFlags.Instance)!.GetValue(popup));
            if(clicks!=cycle+1)throw new Exception("A physical sidebar click did not fire Button.Click exactly once");
            if(popups.Length!=1)throw new Exception("Actual toolbar click failed to open the action popup");
            var popupCore=(CoreWebView2)popups[0].GetType().GetProperty("WebView")!.GetValue(popups[0])!;
            var popupHwnd=WinRT.Interop.WindowNative.GetWindowHandle(popups[0]);
            var popupPoint=new Point{X=popups[0].AppWindow.Position.X+popups[0].AppWindow.Size.Width/2,Y=popups[0].AppWindow.Position.Y+popups[0].AppWindow.Size.Height/2};
            Console.WriteLine("Popup layer: hwnd="+popupHwnd+", owner="+SidebarGetWindow(popupHwnd,4)+", expectedOwner="+owner+", centerHit="+GetAncestor(WindowFromPoint(popupPoint),2)+", foreground="+GetForegroundWindow());
            if(SidebarGetWindow(popupHwnd,4)!=owner||GetAncestor(WindowFromPoint(popupPoint),2)!=popupHwnd)throw new Exception("The visible popup is covered by the main window");
            if(!(bool)popups[0].GetType().GetField("_popupShown",BindingFlags.NonPublic|BindingFlags.Instance)!.GetValue(popups[0])!)throw new Exception("Actual toolbar click created an invisible popup");
            Console.WriteLine("Actual action popup menu="+await popupCore.ExecuteScriptAsync("({url:location.href,menu:document.body.textContent.includes('Sidebar control panel'),width:innerWidth,height:innerHeight,body:document.body.getBoundingClientRect().height,text:document.body.textContent.slice(0,700),margins:['margin-left','margin-right'].map(k=>String(document.body.computedStyleMap().get(k)))})"));
            if(await popupCore.ExecuteScriptAsync("document.body.textContent.includes("+JsonSerializer.Serialize(userData?"打开控制面板":"Sidebar control panel")+")")!="true")throw new Exception("Actual popup did not target the active page's user-script menu");
            if(await popupCore.ExecuteScriptAsync("Math.abs(innerWidth-document.body.getBoundingClientRect().width)<=1&&Math.abs(innerHeight-document.body.getBoundingClientRect().height)<=1")!="true")throw new Exception("The centered popup contains excess blank space");
            var expectedCount=userData?"2":"1";
            if(button.Tag?.ToString()?.Contains("\"text\":\""+expectedCount+"\"")!=true)throw new Exception("The real Tampermonkey toolbar never rendered its active script count");
            Console.WriteLine("PASS: physical sidebar click opens Tampermonkey popup and real script-count badge is rendered");
            foreach(Window popup in windows.Cast<Window>().ToArray())popup.Close();
            }
            string Signature()=>button.Tag?.GetType().GetProperty("Signature")?.GetValue(button.Tag)?.ToString()??"{}";
            string Badge(){using var state=JsonDocument.Parse(Signature());return state.RootElement.TryGetProperty("text",out var text)?text.GetString()??"":"?";}
            string Icon(){using var state=JsonDocument.Parse(Signature());return state.RootElement.GetProperty("iconUrl").GetString()!;}
            var activeIcon=Icon();
            var rendered=new Microsoft.UI.Xaml.Media.Imaging.RenderTargetBitmap();await rendered.RenderAsync(button);
            using(var reader=Windows.Storage.Streams.DataReader.FromBuffer(await rendered.GetPixelsAsync()))
            {
                var pixels=new byte[reader.UnconsumedBufferLength];reader.ReadBytes(pixels);var red=0;
                for(var p=0;p<pixels.Length;p+=4)if(pixels[p+2]>150&&pixels[p+1]<80&&pixels[p]<100&&pixels[p+3]>100)red++;
                if(red==0)throw new Exception("The actual Tampermonkey count badge is invisible");
                Console.WriteLine("PASS: real Tampermonkey badge="+Badge()+", rendered red pixels="+red);
            }
            pane.Navigate("https://example.test/no-userscripts");
            await Task.Delay(2000);
            Console.WriteLine("Inactive page source="+pane.CurrentUri+", badge="+Badge()+", iconChanged="+(Icon()!=activeIcon));
            Console.WriteLine("Inactive controller="+await controller.CoreWebView2.ExecuteScriptAsync("({source:globalThis.__grancypherActionSource,busy:globalThis.__grancypherActionReading})"));
            await Until(()=>Task.FromResult(Badge()==""));
            Console.WriteLine("PASS: leaving the matched page clears the active script count");
            pane.Navigate("https://game.granbluefantasy.jp/#mypage");
            await Until(()=>Task.FromResult(Badge()==(userData?"2":"1")&&Icon()==activeIcon));
            Console.WriteLine("PASS: returning to the matched page restores the active count and icon");
            async Task SetEnabled(bool enabled)=>await (Task<JsonElement>)typeof(MainWindow).GetMethod("ExecuteExtensionAsync",BindingFlags.NonPublic|BindingFlags.Instance)!.Invoke(_window,[tm,"chrome.runtime.sendMessage({method:'setOption',origin:'action',name:'enabled',value:"+(enabled?"true":"false")+"})"])!;
            try
            {
                await SetEnabled(false);
                core.Reload();
                await Until(()=>Task.FromResult(Icon()!=activeIcon));
                Console.WriteLine("PASS: disabling Tampermonkey through its own API renders its inactive icon");
            }
            finally{await SetEnabled(true);}
            core.Reload();
            await Until(()=>Task.FromResult(Badge()==(userData?"2":"1")&&Icon()==activeIcon));
            Console.WriteLine("PASS: enabling Tampermonkey restores its active icon and real script count");
        }
        finally
        {
            GetCursorPos(out var current);if(GetAncestor(WindowFromPoint(current),2)==owner)SetCursorPos(oldPosition.X,oldPosition.Y);
            foreach(Window popup in windows.Cast<Window>().ToArray())popup.Close();
        }
    }
    [System.Runtime.InteropServices.DllImport("user32.dll",EntryPoint="SendMessageW")]private static extern nint SidebarSendMessage(nint window,uint message,nuint wParam,nint lParam);
    [System.Runtime.InteropServices.DllImport("user32.dll",EntryPoint="GetWindow")]private static extern nint SidebarGetWindow(nint window,uint command);
    [System.Runtime.InteropServices.ComImport,System.Runtime.InteropServices.Guid("AA509086-5CA9-4C25-8F95-589D3C07B48A")]private class SidebarVirtualDesktopManager{}
    [System.Runtime.InteropServices.ComImport,System.Runtime.InteropServices.Guid("A5CD92FF-29BE-454C-8D04-D82879FB3F1B"),System.Runtime.InteropServices.InterfaceType(System.Runtime.InteropServices.ComInterfaceType.InterfaceIsIUnknown)]
    private interface ISidebarVirtualDesktopManager{
        void IsWindowOnCurrentVirtualDesktop(nint window,[System.Runtime.InteropServices.MarshalAs(System.Runtime.InteropServices.UnmanagedType.Bool)]out bool current);
        void GetWindowDesktopId(nint window,out Guid desktop);
        void MoveWindowToDesktop(nint window,ref Guid desktop);
    }
}
