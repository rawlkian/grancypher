using System.Text;
using System.Text.Json;
using System.Runtime.InteropServices;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Web.WebView2.Core;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunSidebarMenuAudioProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        { HomeUrl = "about:blank", ChromeExtensionsEnabled = true, CheckForUpdatesOnStartup = false }));
        await AppServices.InitializeAsync();
        var arguments=Environment.GetCommandLineArgs();
        var scriptArgument=Array.IndexOf(arguments,"--audio-script");
        var original = await UserScriptService.LoadFileAsync(scriptArgument>=0?arguments[scriptArgument+1]:Path.GetFullPath("examples/userscripts/GBF-Tab-Mute-Fixed.user.js"));
        AppServices.Settings.Current.UserScripts = [original];
        _window = new MainWindow(); _window.AppWindow.Show(false);
        var pane = Field<BrowserPane>(_window, "PrimaryBrowser");
        var view = (WebView2)pane.FindName("GameView");
        await Until(() => Task.FromResult(view.CoreWebView2 is not null));
        var core = view.CoreWebView2;
        core.AddWebResourceRequestedFilter("https://game.granbluefantasy.jp/*", CoreWebView2WebResourceContext.All);
        core.WebResourceRequested += (_, args) => args.Response = core.Environment.CreateWebResourceResponse(
            new MemoryStream(Encoding.UTF8.GetBytes("<html><body>Local audio fixture</body></html>")).AsRandomAccessStream(), 200, "OK", "Content-Type: text/html");
        pane.Navigate("https://game.granbluefantasy.jp/#fixture");
        await Until(() => Task.FromResult(core.IsMuted));
        Console.WriteLine("PASS: supplied GM.audio script mutes the native WebView output");
        var apiScript = new UserScriptEntry { Source = """
            // ==UserScript==
            // @name Audio API fixture
            // @match https://game.granbluefantasy.jp/*
            // @run-at document-start
            // @grant GM.audio
            // ==/UserScript==
            (async()=>{
              const events=[],listener=event=>events.push(event);
              const before=await GM_audio.getState();
              await GM.audio.addStateChangeListener(listener);
              const callback=await new Promise(resolve=>GM_audio.setMute({isMuted:false},error=>resolve(error===undefined)));
              await new Promise(resolve=>setTimeout(resolve,100));
              await GM.audio.removeStateChangeListener(listener);
              const voidResult=await GM.audio.setMute({isMuted:true});
              globalThis.audioApiResult={before,callback,voidResult:voidResult===undefined,events};
            })();
            """ };
        AppServices.Settings.Current.UserScripts = [apiScript];
        await pane.RefreshUserScriptsAsync(); core.Reload();
        await Until(async()=>await core.ExecuteScriptAsync("!!globalThis.audioApiResult")=="true");
        using(var result=JsonDocument.Parse(await core.ExecuteScriptAsync("audioApiResult")))
        {
            var state=result.RootElement;
            if(!state.GetProperty("before").GetProperty("isMuted").GetBoolean()||!state.GetProperty("callback").GetBoolean()||!state.GetProperty("voidResult").GetBoolean()||state.GetProperty("events").GetArrayLength()!=1)
                throw new Exception("GM audio callback, Promise or listener semantics failed");
        }
        core.IsMuted=false;
        AppServices.Settings.Current.UserScripts=[await UserScriptService.LoadFileAsync(Path.GetFullPath("examples/userscripts/GBF-Auto-Mute-Fixed.user.js"))];
        await pane.RefreshUserScriptsAsync();
        await core.AddScriptToExecuteOnDocumentCreatedAsync("globalThis.muteGains=[];const originalGain=AudioContext.prototype.createGain;AudioContext.prototype.createGain=function(){const gain=originalGain.call(this);muteGains.push(gain);return gain;};");
        core.Reload(); await Until(async()=>await core.ExecuteScriptAsync("document.readyState==='complete'")=="true");
        using(var result=JsonDocument.Parse(await core.CallDevToolsProtocolMethodAsync("Runtime.evaluate",JsonSerializer.Serialize(new
        { expression="(async()=>{const context=new AudioContext(),oscillator=context.createOscillator(),before=context.createAnalyser(),after=context.createAnalyser();oscillator.connect(before);const returned=oscillator.connect(context.destination);muteGains[0].connect(after);oscillator.start();await context.resume();const audio=document.createElement('audio');document.body.append(audio);await new Promise(r=>setTimeout(r,200));const rms=analyser=>{const values=new Float32Array(analyser.fftSize);analyser.getFloatTimeDomainData(values);return Math.sqrt(values.reduce((sum,x)=>sum+x*x,0)/values.length);};return {before:rms(before),after:rms(after),muted:audio.muted,volume:audio.volume,returnValue:returned===context.destination};})()",awaitPromise=true,returnByValue=true,userGesture=true }))))
        {
            var sample=result.RootElement.GetProperty("result").GetProperty("value");
            if(sample.GetProperty("before").GetDouble()<0.01||sample.GetProperty("after").GetDouble()!=0||!sample.GetProperty("muted").GetBoolean()||!sample.GetProperty("returnValue").GetBoolean())throw new Exception("Corrected userscript did not mute actual Web Audio/HTML media");
        }
        Console.WriteLine("PASS: GM audio callbacks, Promise<void>, listener add/remove and corrected userscript's real zero-gain Web Audio output");
        var blocker = new Window { Content = new TextBlock { Text = "Isolated pinned panel" } };
        (blocker.AppWindow.Presenter as OverlappedPresenter)!.IsAlwaysOnTop = true;
        blocker.AppWindow.MoveAndResize(new Windows.Graphics.RectInt32(_window.AppWindow.Position.X+_window.AppWindow.Size.Width,_window.AppWindow.Position.Y+80,250,700));
        blocker.AppWindow.Show(false);
        var more = Field<MenuFlyout>(_window, "MoreFlyout");
        more.ShowAt(Field<Button>(_window, "MoreButton"));
        await Task.Delay(500);
        var windows = new List<nint>();
        var owner = WinRT.Interop.WindowNative.GetWindowHandle(_window);
        EnumThreadWindows(GetWindowThreadProcessId(owner, out _), (hwnd, _) =>
        {
            var name = new StringBuilder(256); GetClassNameForMenu(hwnd, name, name.Capacity);
            if (name.ToString().Contains("PopupWindowSiteBridge"))
            {
                Console.WriteLine($"Menu HWND {hwnd:X} owner {GetMenuWindow(hwnd,4):X} topmost {(GetMenuStyle(hwnd,-20).ToInt64()&8)!=0}");
                windows.Add(hwnd);
            }
            return true;
        }, 0);
        if (windows.Count == 0 || !windows.Any(hwnd => (GetMenuStyle(hwnd,-20).ToInt64()&8)!=0)) throw new Exception("Sidebar flyout remains below pinned windows");
        var popupHwnd=windows.First(hwnd=>GetMenuWindow(hwnd,4)==owner);
        GetMenuRect(popupHwnd,out var menuRect);
        more.Hide();await Task.Delay(100);
        blocker.AppWindow.MoveAndResize(new Windows.Graphics.RectInt32(menuRect.Left,menuRect.Top,menuRect.Right-menuRect.Left,menuRect.Bottom-menuRect.Top));
        more.ShowAt(Field<Button>(_window,"MoreButton"));await Task.Delay(250);
        var hit=GetMenuRoot(MenuWindowFromPoint(new MenuPoint((menuRect.Left+menuRect.Right)/2,(menuRect.Top+menuRect.Bottom)/2)),2);
        if(hit!=popupHwnd)throw new Exception("Overlapping pinned window still intercepts the sidebar menu");
        more.Hide(); await Task.Delay(200);
        if ((_window.AppWindow.Presenter as OverlappedPresenter)!.IsAlwaysOnTop) throw new Exception("Menu permanently changed main window pinning");
        blocker.Close();
        Console.WriteLine("PASS: sidebar menu raised over pinned panels and main pinning preserved");
        _window.Close(); Exit();
    }
    private delegate bool MenuEnum(nint hwnd, nint parameter);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint hwnd,out uint process);
    [DllImport("user32.dll")] private static extern bool EnumThreadWindows(uint thread, MenuEnum callback, nint parameter);
    [DllImport("user32.dll", CharSet=CharSet.Unicode, EntryPoint="GetClassNameW")] private static extern int GetClassNameForMenu(nint hwnd,StringBuilder text,int max);
    [DllImport("user32.dll", EntryPoint="GetWindow")] private static extern nint GetMenuWindow(nint hwnd,uint command);
    [DllImport("user32.dll", EntryPoint="GetWindowLongPtrW")] private static extern nint GetMenuStyle(nint hwnd,int index);
    [StructLayout(LayoutKind.Sequential)] private struct MenuRect { public int Left,Top,Right,Bottom; }
    [StructLayout(LayoutKind.Sequential)] private readonly record struct MenuPoint(int X,int Y);
    [DllImport("user32.dll",EntryPoint="GetWindowRect")] private static extern bool GetMenuRect(nint hwnd,out MenuRect rect);
    [DllImport("user32.dll",EntryPoint="WindowFromPoint")] private static extern nint MenuWindowFromPoint(MenuPoint point);
    [DllImport("user32.dll",EntryPoint="GetAncestor")] private static extern nint GetMenuRoot(nint hwnd,uint flags);
}
