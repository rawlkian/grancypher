using System.Text;
using Microsoft.Web.WebView2.Core;

internal static class GameInputBoundaryProbe
{
    internal static async Task RunAsync(CoreWebView2 core)
    {
        var arguments = Environment.GetCommandLineArgs();
        var index = Array.IndexOf(arguments, "--touch-module-path");
        var module = index < 0 ? File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "game-touch-model.js"))
            : ExtractModule(File.ReadAllText(arguments[index + 1]));
        var dependency = File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "game-touch-dependency.js"));
        var jqueryIndex = Array.IndexOf(arguments, "--jquery-path");
        var jquery = "";
        if (jqueryIndex >= 0)
        {
            jquery = File.ReadAllText(arguments[jqueryIndex + 1]);
            var end = jquery.IndexOf("\ndefine(\"underscore\"", StringComparison.Ordinal);
            if (end >= 0) jquery = jquery[..end];
        }
        const string address = "https://game.granbluefantasy.jp/input-boundary-probe";
        core.AddWebResourceRequestedFilter(address + "*", CoreWebView2WebResourceContext.All);
        void Requested(object? sender, CoreWebView2WebResourceRequestedEventArgs args)
        {
            var content = args.Request.Uri.EndsWith("jquery.js") ? jquery
                : args.Request.Uri.EndsWith("dependency.js") ? dependency
                : args.Request.Uri.EndsWith("module.js") ? module : """
                <!doctype html><style>body{margin:0}#mobage-game-container,#gree-game-container{width:321.026px}
                canvas{display:block;width:320px;height:220px}</style>
                <div id="mobage-game-container"><canvas id="map" width="640" height="440"></canvas></div>
                <script src="input-boundary-probe/jquery.js"></script>
                <script src="input-boundary-probe/dependency.js"></script>
                <script>window.originalWidth=jQuery.fn?.width;</script>
                <script src="input-boundary-probe/module.js"></script>
                <script>window.touchHits=[];map.addEventListener('touchstart', e=>touchHits.push({
                    x:e.changedTouches[0].pageX,y:e.changedTouches[0].pageY}));
                define('boundary-probe',['jquery'],$=>$);window.fixtureReady=true;</script>
                """;
            args.Response = core.Environment.CreateWebResourceResponse(new MemoryStream(Encoding.UTF8.GetBytes(content)),
                200, "OK", "Content-Type: " + (args.Request.Uri.EndsWith(".js") ? "text/javascript" : "text/html"));
        }
        core.WebResourceRequested += Requested;
        async Task Navigate()
        {
            var done = new TaskCompletionSource();
            void Completed(object? sender, CoreWebView2NavigationCompletedEventArgs args) => done.TrySetResult();
            core.NavigationCompleted += Completed;
            try { core.Navigate(address); await done.Task.WaitAsync(TimeSpan.FromSeconds(15)); }
            finally { core.NavigationCompleted -= Completed; }
            if (await core.ExecuteScriptAsync("window.fixtureReady===true") != "true") throw new Exception("Boundary fixture failed to load");
        }
        async Task Check(string expression, string label)
        {
            if (await core.ExecuteScriptAsync(expression) != "true") throw new Exception(label + ": " + await core.ExecuteScriptAsync("window.boundaryFailure"));
        }
        string? registration = null;
        try
        {
            await Navigate();
            await core.ExecuteScriptAsync("""
                document.documentElement.style.setProperty('zoom','130%','important');
                window.press=(x)=>{
                    touchHits=[];map.dispatchEvent(new MouseEvent('mousedown',{bubbles:true,clientX:x,clientY:20}));
                    map.dispatchEvent(new MouseEvent('mouseup',{bubbles:true,clientX:x,clientY:20}));
                    return touchHits.length;
                };
                """);
            await Check("press(346)===0", "Unpatched bridge must reproduce rejected chapter click");
            Console.WriteLine("PASS: unpatched desktop touch bridge rejects the reported chapter coordinate");
            registration = await core.AddScriptToExecuteOnDocumentCreatedAsync(GranblueBrowser.Services.GameInputBoundaryScript.Source);
            await Navigate();
            await Check("otherDependency===jQuery&&define.amd.fixture===true", "Unrelated AMD dependencies and define.amd must be preserved");
            await Check("""
                (()=>{
                    const container=map.parentElement;
                    for(const id of ['mobage-game-container','gree-game-container']) {
                      container.id=id;Game.gameContainer.selector='#'+id;
                      for(const pageZoom of [.5,1,1.2,1.3,2.5])
                      for(const size of [1,1.5,2]) {
                        document.documentElement.style.setProperty('zoom',pageZoom,'important');
                        container.style.zoom=size;
                        container.style.marginLeft='18px';
                        if(jQuery.fn?.width!==originalWidth){window.boundaryFailure='global jQuery changed';return false;}
                        const bounds=map.getBoundingClientRect();
                        for(const fraction of [.5,.9,.98]) {
                          touchHits=[];const x=bounds.left+bounds.width*fraction;
                          map.dispatchEvent(new MouseEvent('mousedown',{bubbles:true,clientX:x,clientY:20}));
                          map.dispatchEvent(new MouseEvent('mouseup',{bubbles:true,clientX:x,clientY:20}));
                          if(touchHits.length!==1||Math.abs(touchHits[0].x-x)>1){window.boundaryFailure={id,pageZoom,size,fraction,x,hits:touchHits,hook:window.__grancypherInputBoundary};return false;}
                        }
                      }
                    }
                    return true;
                })()
                """, "Corrected bridge must accept canvas coordinates after zoom, Size and platform changes");
            Console.WriteLine("PASS: corrected bridge accepts 90 input positions across page zoom, Size, offset and Mobage/GREE layouts; global jQuery preserved");
            await Navigate();
            await Check("otherDependency===jQuery&&define.amd.fixture===true", "Boundary correction must survive navigation");
            Console.WriteLine($"PASS: document-start correction survives navigation; module={(index < 0 ? "offline model" : "supplied real util/touch")}");
        }
        finally
        {
            if (registration is not null) core.RemoveScriptToExecuteOnDocumentCreated(registration);
            core.WebResourceRequested -= Requested;
            core.RemoveWebResourceRequestedFilter(address + "*", CoreWebView2WebResourceContext.All);
        }
    }

    private static string ExtractModule(string source)
    {
        var start = source.IndexOf("define('util/touch'", StringComparison.Ordinal);
        if (start < 0) throw new Exception("Supplied file does not contain the named util/touch module");
        var end = source.IndexOf("\ndefine(", start, StringComparison.Ordinal);
        return end < 0 ? source[start..] : source[start..end];
    }
}
