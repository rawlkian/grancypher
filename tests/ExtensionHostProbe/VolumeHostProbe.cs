using System.Reflection;
using System.Text;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Web.WebView2.Core;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunVolumeHostProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory,"settings.json"),JsonSerializer.Serialize(new AppSettings
        { HomeUrl="about:blank", ChromeExtensionsEnabled=true, CheckForUpdatesOnStartup=false }));
        await AppServices.InitializeAsync();
        AppServices.Settings.Current.UserScripts = [];
        _window=new MainWindow();_window.AppWindow.Show(false);
        var pane=Field<BrowserPane>(_window,"PrimaryBrowser");var view=(WebView2)pane.FindName("GameView");
        await Until(()=>Task.FromResult(view.CoreWebView2 is not null));var core=view.CoreWebView2;
        core.NewWindowRequested -= BrowserPopupService.OnNewWindowRequested;
        core.NewWindowRequested += (_, args) => args.Handled = true;
        core.AddWebResourceRequestedFilter("https://audio-fixture.test/*",CoreWebView2WebResourceContext.All);
        core.WebResourceRequested+=(_,args)=>args.Response=core.Environment.CreateWebResourceResponse(new MemoryStream(Encoding.UTF8.GetBytes("<html><body>Local oscillator fixture</body></html>")).AsRandomAccessStream(),200,"OK","Content-Type: text/html");
        pane.Navigate("https://audio-fixture.test/");
        await Until(async()=>await core.ExecuteScriptAsync("location.href==='https://audio-fixture.test/'&&document.readyState==='complete'")=="true");
        await core.CallDevToolsProtocolMethodAsync("Runtime.evaluate",JsonSerializer.Serialize(new
        { expression="globalThis.toneContext=new AudioContext();const oscillator=toneContext.createOscillator();oscillator.frequency.value=440;const gain=toneContext.createGain();gain.gain.value=0.01;oscillator.connect(gain).connect(toneContext.destination);oscillator.start();toneContext.resume();",userGesture=true }));
        var source=@"C:\Users\taki\AppData\Local\Google\Chrome\User Data\Profile 1\Extensions\jghecgabfgfdldnmbfkhmffcabddioke\2.4.0_0";
        var entry=await AppServices.Extensions.AddAsync(core.Profile,source,new BrowserExtensionEntry{PinnedToToolbar=true});
        var controllers=Field<System.Collections.IDictionary>(_window,"_extensionControllers");
        await Until(()=>Task.FromResult(controllers.Contains(entry.Id)));
        var execute=typeof(MainWindow).GetMethod("ExecuteExtensionAsync",BindingFlags.Instance|BindingFlags.NonPublic)!;
        Task<JsonElement> Extension(string expression)=>(Task<JsonElement>)execute.Invoke(_window,[entry,expression])!;
        var denied=await Extension("chrome.tabCapture.getMediaStreamId({targetTabId:(await chrome.tabs.query({url:'https://audio-fixture.test/'}))[0].id}).then(()=>false,error=>error.message.includes('Invoke'))");
        if(!denied.GetBoolean())throw new Exception("Capture did not require toolbar activation");
        await (Task)typeof(MainWindow).GetMethod("OpenExtensionActionAsync",BindingFlags.Instance|BindingFlags.NonPublic)!.Invoke(_window,[entry])!;
        await Task.Delay(1800);
        var windows=(System.Collections.IEnumerable)typeof(BrowserPopupService).GetField("OpenWindows",BindingFlags.Static|BindingFlags.NonPublic)!.GetValue(null)!;
        CoreWebView2? popup=null;
        foreach(var window in windows){var candidate=(CoreWebView2)window.GetType().GetProperty("WebView")!.GetValue(window)!;if(candidate.Source.StartsWith($"chrome-extension://{entry.ExtensionId}/"))popup=candidate;}
        if(popup is null)throw new Exception("Volume Master popup was not created");
        await Until(async()=>
        {
            using var slider=JsonDocument.Parse(await popup.CallDevToolsProtocolMethodAsync("Runtime.evaluate",JsonSerializer.Serialize(new { expression="document.querySelector('.js-volume-slider__slider')" })));
            if(!slider.RootElement.GetProperty("result").TryGetProperty("objectId",out var objectId))return false;
            using var listeners=JsonDocument.Parse(await popup.CallDevToolsProtocolMethodAsync("DOMDebugger.getEventListeners",JsonSerializer.Serialize(new { objectId=objectId.GetString() })));
            return listeners.RootElement.GetProperty("listeners").EnumerateArray().Any(listener=>listener.GetProperty("type").GetString()=="input");
        });
        await popup.CallDevToolsProtocolMethodAsync("Runtime.enable","{}");
        popup.GetDevToolsProtocolEventReceiver("Runtime.exceptionThrown").DevToolsProtocolEventReceived+=(_,args)=>Console.WriteLine("Volume popup error: "+args.ParameterObjectAsJson);
        popup.GetDevToolsProtocolEventReceiver("Runtime.consoleAPICalled").DevToolsProtocolEventReceived+=(_,args)=>Console.WriteLine("Volume popup console: "+args.ParameterObjectAsJson);
        await popup.ExecuteScriptAsync("(()=>{const slider=document.querySelector('.js-volume-slider__slider');if(!slider)throw new Error('Slider missing');slider.value=34;slider.dispatchEvent(new Event('input',{bubbles:true}));slider.dispatchEvent(new Event('change',{bubbles:true}));})()");
        var tab=await Extension("(await chrome.tabs.query({url:'https://audio-fixture.test/'}))[0]");var id=tab.GetProperty("id").GetInt32();
        await Task.Delay(9000);
        var helper=Field<WebView2>(_window,"_captureHelperView");
        Console.WriteLine("Helper captures: "+await helper.CoreWebView2.ExecuteScriptAsync("({captures:Array.from(captures.keys()),states:Array.from(captures.values()).map(v=>({peer:v.pc.connectionState,tracks:v.stream.getTracks().map(t=>({kind:t.kind,state:t.readyState}))}))})"));
        using var targets=JsonDocument.Parse(await core.CallDevToolsProtocolMethodAsync("Target.getTargets","{}"));
        var targetId=targets.RootElement.GetProperty("targetInfos").EnumerateArray().First(t=>t.GetProperty("url").GetString()==$"chrome-extension://{entry.ExtensionId}/html/offscreen.html").GetProperty("targetId").GetString();
        using var attached=JsonDocument.Parse(await core.CallDevToolsProtocolMethodAsync("Target.attachToTarget",JsonSerializer.Serialize(new { targetId,flatten=true })));
        var session=attached.RootElement.GetProperty("sessionId").GetString()!;
        async Task<JsonElement> Offscreen(string expression)
        {
            using var result=JsonDocument.Parse(await core.CallDevToolsProtocolMethodForSessionAsync(session,"Runtime.evaluate",JsonSerializer.Serialize(new { expression,awaitPromise=true,returnByValue=true })));
            if(result.RootElement.TryGetProperty("exceptionDetails",out var error))throw new Exception(error.ToString());
            return result.RootElement.GetProperty("result").GetProperty("value").Clone();
        }
        var data=await Offscreen($"(()=>{{const state=audioStates[{id}];return state?{{gain:state.gainNode.gain.value,context:state.audioContext.state}}:null;}})()");
        Console.WriteLine("Volume Master actual graph: "+data);
        Console.WriteLine("Tone source: "+await core.ExecuteScriptAsync("({state:toneContext.state,time:toneContext.currentTime})")+" nativeAudible="+core.IsDocumentPlayingAudio);
        Console.WriteLine("Helper audio level: "+await helper.CoreWebView2.CallDevToolsProtocolMethodAsync("Runtime.evaluate",JsonSerializer.Serialize(new { expression="(async()=>{const state=Array.from(captures.values())[0];globalThis.probeContext=new AudioContext();await probeContext.resume();const input=probeContext.createMediaStreamSource(state.stream),analyser=probeContext.createAnalyser();input.connect(analyser);await new Promise(r=>setTimeout(r,300));const values=new Float32Array(analyser.fftSize);analyser.getFloatTimeDomainData(values);return {rms:Math.sqrt(values.reduce((sum,x)=>sum+x*x,0)/values.length),track:state.stream.getAudioTracks()[0].muted};})()",awaitPromise=true,returnByValue=true,userGesture=true })));
        if(data.ValueKind!=JsonValueKind.Object||Math.Abs(data.GetProperty("gain").GetDouble()-2.5)>0.001)throw new Exception("Slider did not control the real capture gain");
        var signal=await Offscreen($"(async()=>{{const state=audioStates[{id}];const analyser=state.audioContext.createAnalyser();state.gainNode.connect(analyser);await new Promise(r=>setTimeout(r,300));const data=new Float32Array(analyser.fftSize);analyser.getFloatTimeDomainData(data);return {{rms:Math.sqrt(data.reduce((sum,x)=>sum+x*x,0)/data.length),context:state.audioContext.state}};}})()");
        Console.WriteLine("Volume Master processed signal: "+signal);
        Console.WriteLine("Relay stats: "+await helper.CoreWebView2.CallDevToolsProtocolMethodAsync("Runtime.evaluate",JsonSerializer.Serialize(new { expression="(async()=>{const state=Array.from(captures.values())[0],stats=await state.pc.getStats();return {time:state.context.currentTime,stats:Array.from(stats.values()).filter(s=>['media-source','outbound-rtp','remote-inbound-rtp'].includes(s.type)).map(s=>({type:s.type,bytesSent:s.bytesSent,packetsSent:s.packetsSent,totalAudioEnergy:s.totalAudioEnergy,audioLevel:s.audioLevel,packetsLost:s.packetsLost}))};})()",awaitPromise=true,returnByValue=true })));
        if(signal.GetProperty("rms").GetDouble()<0.00001)throw new Exception("Captured graph contains no real audio signal");
        await popup.ExecuteScriptAsync("(()=>{const slider=document.querySelector('.js-volume-slider__slider');slider.value=0;slider.dispatchEvent(new Event('input',{bubbles:true}));slider.dispatchEvent(new Event('change',{bubbles:true}));})()");
        await Task.Delay(400);
        data=await Offscreen($"audioStates[{id}].gainNode.gain.value");
        if(data.GetDouble()!=0)throw new Exception("Volume Master zero volume did not mute its audio graph");
        data=await Offscreen($"(async()=>{{const state=audioStates[{id}],analyser=state.audioContext.createAnalyser();state.gainNode.connect(analyser);await new Promise(r=>setTimeout(r,150));const values=new Float32Array(analyser.fftSize);analyser.getFloatTimeDomainData(values);analyser.disconnect();return Math.max(...values.map(Math.abs));}})()");
        if(data.GetDouble()!=0)throw new Exception("Zero volume still contains a nonzero audio signal");
        var muted=await Extension($"chrome.tabs.update({id},{{muted:true}})");
        if(!core.IsMuted||!muted.GetProperty("mutedInfo").GetProperty("muted").GetBoolean())throw new Exception("Standard tabs.update mute did not reach WebView output");
        await Extension($"chrome.tabs.update({id},{{muted:false}})");
        if(core.IsMuted)throw new Exception("Standard tabs.update unmute failed");
        Console.WriteLine("PASS: real Volume Master popup, actual tab audio stream, gain 250%, zero volume, and standard native tab mute/unmute");
        await AppServices.Extensions.SetEnabledAsync(core.Profile,entry,false);
        await Until(async()=>await helper.CoreWebView2.ExecuteScriptAsync("captures.size")=="0");
        var fixture=Path.Combine(AppServices.ConfigurationDirectory,"standard-audio-fixture");Directory.CreateDirectory(fixture);
        File.WriteAllText(Path.Combine(fixture,"manifest.json"),"""
            {"manifest_version":3,"name":"Independent standard audio fixture","version":"1.0","permissions":["tabs","tabCapture"],"action":{"default_popup":"popup.html"}}
            """);
        File.WriteAllText(Path.Combine(fixture,"popup.html"),"<html><body>Standard audio fixture</body></html>");
        entry=await AppServices.Extensions.AddAsync(core.Profile,fixture);
        await Until(()=>Task.FromResult(controllers.Contains(entry.Id)));
        denied=await Extension($"new Promise(resolve=>chrome.tabCapture.getMediaStreamId({{targetTabId:{id}}},value=>resolve({{denied:!value,error:chrome.runtime.lastError?.message}})))");
        if(!denied.GetProperty("denied").GetBoolean()||!denied.GetProperty("error").GetString()!.Contains("Invoke"))throw new Exception("Callback capture authorization/lastError semantics failed");
        await (Task)typeof(MainWindow).GetMethod("OpenExtensionActionAsync",BindingFlags.Instance|BindingFlags.NonPublic)!.Invoke(_window,[entry])!;
        var generic=await Extension($"(async()=>{{globalThis.captureEvents=[];chrome.tabCapture.onStatusChanged.addListener(info=>captureEvents.push(info));const streamId=await chrome.tabCapture.getMediaStreamId({{targetTabId:{id}}});globalThis.fixtureStream=await navigator.mediaDevices.getUserMedia({{audio:{{mandatory:{{chromeMediaSource:'tab',chromeMediaSourceId:streamId}}}},video:false}});const context=globalThis.fixtureContext=new AudioContext(),input=context.createMediaStreamSource(fixtureStream),analyser=context.createAnalyser();input.connect(analyser);await context.resume();await new Promise(r=>setTimeout(r,350));const data=new Float32Array(analyser.fftSize);analyser.getFloatTimeDomainData(data);return {{rms:Math.sqrt(data.reduce((sum,x)=>sum+x*x,0)/data.length),captures:await chrome.tabCapture.getCapturedTabs()}};}})()");
        if(generic.GetProperty("rms").GetDouble()<0.00001||generic.GetProperty("captures").GetArrayLength()!=1)throw new Exception("Independent standard extension did not receive actual audio/capture metadata");
        await Extension("(()=>{fixtureStream.getTracks().forEach(track=>track.stop());fixtureContext.close();return true;})()");
        await Until(async()=>await helper.CoreWebView2.ExecuteScriptAsync("captures.size")=="0");
        var stopped=await Extension("(async()=>{await new Promise(r=>setTimeout(r,300));return {captures:await chrome.tabCapture.getCapturedTabs(),events:captureEvents};})()");
        if(stopped.GetProperty("captures").GetArrayLength()!=0||!stopped.GetProperty("events").EnumerateArray().Any(info=>info.GetProperty("status").GetString()=="stopped"))throw new Exception("Standard stream stop/status cleanup failed");
        core.AddWebResourceRequestedFilter("https://other-audio-fixture.test/*",CoreWebView2WebResourceContext.All);
        pane.Navigate("https://other-audio-fixture.test/");
        await Until(async()=>await core.ExecuteScriptAsync("location.href==='https://other-audio-fixture.test/'&&document.readyState==='complete'")=="true");
        denied=await Extension($"chrome.tabCapture.getMediaStreamId({{targetTabId:{id}}}).then(()=>false,error=>error.message.includes('Invoke'))");
        if(!denied.GetBoolean())throw new Exception("Cross-origin navigation retained old capture authorization");
        pane.Navigate("https://audio-fixture.test/");
        await Until(async()=>await core.ExecuteScriptAsync("location.href==='https://audio-fixture.test/'&&document.readyState==='complete'")=="true");
        await AppServices.Extensions.SetEnabledAsync(core.Profile,entry,false);
        await AppServices.Extensions.SetEnabledAsync(core.Profile,entry,true);
        denied=await Extension($"chrome.tabCapture.getMediaStreamId({{targetTabId:{id}}}).then(()=>false,error=>error.message.includes('Invoke'))");
        if(!denied.GetBoolean())throw new Exception("Re-enabled extension retained old capture authorization");
        var second=Field<BrowserPane>(_window,"SecondaryBrowser");await second.InitializeAsync();
        var secondCore=((WebView2)second.FindName("GameView")).CoreWebView2;
        secondCore.AddWebResourceRequestedFilter("https://audio-fixture.test/*",CoreWebView2WebResourceContext.All);
        secondCore.WebResourceRequested+=(_,args)=>args.Response=secondCore.Environment.CreateWebResourceResponse(new MemoryStream(Encoding.UTF8.GetBytes("<html><body>Same URL, separate native tab</body></html>")).AsRandomAccessStream(),200,"OK","Content-Type: text/html");
        second.Navigate("https://audio-fixture.test/");
        await Until(async()=>await secondCore.ExecuteScriptAsync("location.href==='https://audio-fixture.test/'&&document.readyState==='complete'")=="true");
        var secondId=await Field<ExtensionCaptureBroker>(_window,"_captureBroker").GetTabIdAsync(secondCore);
        if(secondId is null||secondId==id)throw new Exception("Same-URL panes share a native tab identity");
        await Extension($"chrome.tabs.update({secondId},{{muted:true}})");
        if(!secondCore.IsMuted||core.IsMuted)throw new Exception("Same-URL panes were muted together");
        await Extension($"chrome.tabs.update({secondId},{{muted:false}})");
        if(secondCore.IsMuted)throw new Exception("Same-URL secondary pane did not unmute");
        await (Task)typeof(MainWindow).GetMethod("OpenExtensionActionAsync",BindingFlags.Instance|BindingFlags.NonPublic)!.Invoke(_window,[entry])!;
        second.Visibility=Microsoft.UI.Xaml.Visibility.Visible;
        typeof(MainWindow).GetField("_activePane",BindingFlags.Instance|BindingFlags.NonPublic)!.SetValue(_window,second);
        await (Task)typeof(MainWindow).GetMethod("OpenExtensionActionAsync",BindingFlags.Instance|BindingFlags.NonPublic)!.Invoke(_window,[entry])!;
        var grants=await Extension($"Promise.all([{id},{secondId}].map(targetTabId=>chrome.tabCapture.getMediaStreamId({{targetTabId}})))");
        if(grants.GetArrayLength()!=2)throw new Exception("Activating a second tab revoked the first tab's activation");
        Console.WriteLine("PASS: independent extension identity, callback errors, real PCM, getCapturedTabs/status events, track stop, disable cleanup and revoked activation");
        Console.WriteLine("PASS: duplicate-URL panes retain separate native tab identities and independent mute state");
        // OnLaunched closes the window once and lets WinUI finish shutdown.
    }
}
