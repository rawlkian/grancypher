using System.Text;
using Microsoft.Web.WebView2.Core;

internal static class GameInputBoundaryProbe
{
    internal static async Task RunAsync(CoreWebView2 core)
    {
        const string formula = "(n.offset().left+n.width())*n.css('zoom')";
        var unrelated = "define('other',[],function(){return " + formula + ";});";
        var known = "define('util/touch',['jquery'],function(n){return " + formula + ";});";
        if (!GranblueBrowser.Services.GameInputBoundaryService.TryRewrite(known + "\n" + unrelated, out var rewritten) ||
            !rewritten.EndsWith(unrelated, StringComparison.Ordinal) ||
            GranblueBrowser.Services.GameInputBoundaryService.TryRewrite(rewritten, out _) ||
            GranblueBrowser.Services.GameInputBoundaryService.TryRewrite(unrelated, out _) ||
            GranblueBrowser.Services.GameInputBoundaryService.TryRewrite(known.Replace(formula, formula + "+" + formula), out _))
            throw new Exception("Boundary response rewrite must be scoped, idempotent and fail open for ambiguous revisions");
        var arguments = Environment.GetCommandLineArgs();
        var index = Array.IndexOf(arguments, "--touch-module-path");
        var module = index < 0 ? File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "game-touch-model.js"))
            : ExtractModule(File.ReadAllText(arguments[index + 1]));
        var dependency = File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "game-touch-dependency.js"));
        var jqueryIndex = Array.IndexOf(arguments, "--jquery-path");
        var loaderIndex = Array.IndexOf(arguments, "--requirejs-path");
        var loader = loaderIndex < 0 ? "" : File.ReadAllText(arguments[loaderIndex + 1]);
        var jquery = "";
        if (jqueryIndex >= 0)
        {
            jquery = File.ReadAllText(arguments[jqueryIndex + 1]);
            var end = jquery.IndexOf("\ndefine(\"underscore\"", StringComparison.Ordinal);
            if (end >= 0) jquery = jquery[..end];
        }
        const string address = "https://game.granbluefantasy.jp/input-boundary-probe";
        const string moduleAddress = "https://prd-game-a-granbluefantasy.akamaized.net/assets/1791424018/js/lib/locallib.js";
        core.AddWebResourceRequestedFilter(address + "*", CoreWebView2WebResourceContext.All);
        core.AddWebResourceRequestedFilter(moduleAddress + "*", CoreWebView2WebResourceContext.All);
        void Requested(object? sender, CoreWebView2WebResourceRequestedEventArgs args)
        {
            var unknown = args.Request.Uri == moduleAddress + "?v=unknown";
            var error = args.Request.Uri == moduleAddress + "?v=http-error";
            var content = unknown ? "window.futureModuleLoaded=true;" : error ? "unavailable"
                : args.Request.Uri.EndsWith("require.js") ? loader
                : args.Request.Uri.EndsWith("jquery.js") ? jquery
                : args.Request.Uri.EndsWith("dependency.js") ? dependency
                : args.Request.Uri.StartsWith(moduleAddress) ? module : """
                <!doctype html><style>body{margin:0}#mobage-game-container,#gree-game-container{width:321.026px}
                canvas{display:block;width:320px;height:220px}</style>
                <div id="mobage-game-container"><canvas id="map" width="640" height="440"></canvas></div>
                <script src="input-boundary-probe/require.js"></script>
                <script src="input-boundary-probe/jquery.js"></script>
                <script src="input-boundary-probe/dependency.js"></script>
                <script>window.originalWidth=jQuery.fn?.width;window.originalDefine=define;</script>
                <script src="https://prd-game-a-granbluefantasy.akamaized.net/assets/1791424018/js/lib/locallib.js"></script>
                <script>window.touchHits=[];map.addEventListener('touchstart', e=>touchHits.push({
                    x:e.changedTouches[0].pageX,y:e.changedTouches[0].pageY}));
                define('boundary-probe',['jquery'],$=>$);
                if(typeof window.requirejs==='function')
                    require(['util/touch','boundary-probe'],(_,dependency)=>{window.otherDependency=dependency;window.fixtureReady=true;});
                else window.fixtureReady=true;</script>
                """;
            args.Response = core.Environment.CreateWebResourceResponse(new MemoryStream(Encoding.UTF8.GetBytes(content)),
                error ? 503 : 200, error ? "Unavailable" : "OK", "Content-Type: " + (new Uri(args.Request.Uri).AbsolutePath.EndsWith(".js") ? "text/javascript" : "text/html") +
                "\r\nAccess-Control-Allow-Origin: *\r\nETag: \"fixture\"\r\nContent-Length: " + Encoding.UTF8.GetByteCount(content));
        }
        core.WebResourceRequested += Requested;
        async Task Navigate()
        {
            var done = new TaskCompletionSource();
            void Completed(object? sender, CoreWebView2NavigationCompletedEventArgs args) => done.TrySetResult();
            core.NavigationCompleted += Completed;
            try { core.Navigate(address); await done.Task.WaitAsync(TimeSpan.FromSeconds(15)); }
            finally { core.NavigationCompleted -= Completed; }
            for (var attempt=0; attempt<100; attempt++)
            {
                if (await core.ExecuteScriptAsync("window.fixtureReady===true") == "true") return;
                await Task.Delay(50);
            }
            throw new Exception("Boundary fixture failed to load");
        }
        async Task Check(string expression, string label)
        {
            if (await core.ExecuteScriptAsync(expression) != "true") throw new Exception(label + ": " + await core.ExecuteScriptAsync("window.boundaryFailure"));
        }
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
            await GranblueBrowser.Services.GameInputBoundaryService.RegisterAsync(core, Console.WriteLine);
            await GranblueBrowser.Services.GameInputBoundaryService.RegisterAsync(core, Console.WriteLine);
            await Navigate();
            await Check("otherDependency===jQuery&&!!define.amd&&define===originalDefine", "Global define and jQuery identities must be preserved");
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
            await Check("otherDependency===jQuery&&!!define.amd", "Boundary correction must survive navigation");
            await Check("define===originalDefine&&!Object.hasOwn(window,'__grancypherInputBoundary')", "Response correction must leave global AMD untouched");
            await core.ExecuteScriptAsync($$"""
                window.futureModuleLoaded=false;window.responseErrorObserved=false;
                const future=document.createElement('script');future.src='{{moduleAddress}}?v=unknown';document.head.append(future);
                const failed=document.createElement('script');failed.src='{{moduleAddress}}?v=http-error';
                failed.onerror=()=>responseErrorObserved=true;document.head.append(failed);
                """);
            for (var attempt = 0; attempt < 100; attempt++)
            {
                if (await core.ExecuteScriptAsync("futureModuleLoaded&&responseErrorObserved") == "true") break;
                await Task.Delay(50);
            }
            await Check("futureModuleLoaded&&responseErrorObserved", "Unknown source and error responses must continue without hanging");
            Console.WriteLine($"PASS: response correction survives navigation without touching AMD; unmatched/error responses continue; module={(index < 0 ? "offline model" : "supplied real util/touch")}");
        }
        finally
        {
            await GranblueBrowser.Services.GameInputBoundaryService.UnregisterAsync(core);
            core.WebResourceRequested -= Requested;
            core.RemoveWebResourceRequestedFilter(address + "*", CoreWebView2WebResourceContext.All);
            core.RemoveWebResourceRequestedFilter(moduleAddress + "*", CoreWebView2WebResourceContext.All);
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
