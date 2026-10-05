using System.Text.Json;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

internal static class Program
{
    [STAThread]
    private static void Main(string[] args)
    {
        var backend = args.FirstOrDefault() ?? "default";
        if (backend is not ("default" or "gl" or "d3d11"))
            throw new ArgumentException("Backend must be default, gl or d3d11.");
        var output = Path.GetFullPath(args.ElementAtOrDefault(1) ?? $"artifacts/graphics/{backend}");
        Directory.CreateDirectory(output);
        var profile = Path.Combine(Path.GetTempPath(), "Grancypher-GraphicsProbe-" + Guid.NewGuid().ToString("N"));
        ApplicationConfiguration.Initialize();
        using var form = new Form { Text = "Offline graphics diagnosis: " + backend, Width = 700, Height = 600 };
        using var view = new WebView2 { Dock = DockStyle.Fill };
        form.Controls.Add(view);
        form.Shown += async (_, _) =>
        {
            try
            {
                // Isolated profile: never attach to a user's game or change their settings.
                var options = new CoreWebView2EnvironmentOptions
                {
                    AdditionalBrowserArguments = "--enable-logging --log-level=0 --log-file=\"" +
                        Path.Combine(output, "chromium.log") + "\"" +
                        (backend == "default" ? "" : " --use-angle=" + backend)
                };
                var environment = await CoreWebView2Environment.CreateAsync(null, profile, options);
                await view.EnsureCoreWebView2Async(environment);
                var core = view.CoreWebView2;
                async Task Navigate(Action start)
                {
                    var done = new TaskCompletionSource();
                    void Completed(object? s, CoreWebView2NavigationCompletedEventArgs e)
                    {
                        if (e.IsSuccess) done.TrySetResult();
                        else done.TrySetException(new Exception("Navigation failed: " + e.WebErrorStatus));
                    }
                    core.NavigationCompleted += Completed;
                    try { start(); await done.Task.WaitAsync(TimeSpan.FromSeconds(20)); }
                    finally { core.NavigationCompleted -= Completed; }
                }
                await Navigate(() => core.NavigateToString("<!doctype html><title>Offline graphics fixture</title><canvas id='c' width='640' height='480'></canvas>"));
                var renderer = await core.ExecuteScriptAsync("""
                    (()=>{
                      const canvas=document.createElement('canvas'), gl=canvas.getContext('webgl');
                      if(!gl)return {available:false};
                      const ext=gl.getExtension('WEBGL_debug_renderer_info');
                      const info={available:true,renderer:ext?gl.getParameter(ext.UNMASKED_RENDERER_WEBGL):gl.getParameter(gl.RENDERER),
                        vendor:ext?gl.getParameter(ext.UNMASKED_VENDOR_WEBGL):gl.getParameter(gl.VENDOR),version:gl.getParameter(gl.VERSION)};
                      gl.getExtension('WEBGL_lose_context')?.loseContext();return info;
                    })()
                    """);
                await core.ExecuteScriptAsync("""
                    window.probeResult=null;
                    (()=>{
                      const canvas=document.getElementById('c'), ctx=canvas.getContext('2d');
                      const sprite=document.createElement('canvas');sprite.width=sprite.height=64;
                      const sc=sprite.getContext('2d'),g=sc.createRadialGradient(32,32,0,32,32,32);
                      g.addColorStop(0,'#fff');g.addColorStop(.4,'#63f');g.addColorStop(1,'#0000');
                      sc.fillStyle=g;sc.fillRect(0,0,64,64);
                      const deltas=[];let start,previous;
                      function frame(t){
                        start??=t;if(previous!==undefined&&t-start>1000)deltas.push(t-previous);previous=t;
                        ctx.clearRect(0,0,640,480);
                        for(let i=0;i<300;i++){ctx.globalAlpha=.5;ctx.drawImage(sprite,(i*73+t*.12)%640-32,(i*31+t*.08)%480-32);}
                        if(t-start<4000){requestAnimationFrame(frame);return;}
                        const sorted=[...deltas].sort((a,b)=>a-b);
                        window.probeResult={visibility:document.visibilityState,devicePixelRatio,
                          frames:deltas.length,meanMs:deltas.reduce((a,b)=>a+b,0)/deltas.length,
                          p95Ms:sorted[Math.floor(sorted.length*.95)],over33ms:deltas.filter(x=>x>33.34).length};
                      }requestAnimationFrame(frame);
                    })();
                    """);
                string sample = "null";
                var deadline = DateTime.UtcNow.AddSeconds(20);
                while (sample == "null" && DateTime.UtcNow < deadline)
                {
                    await Task.Delay(200);
                    sample = await core.ExecuteScriptAsync("window.probeResult");
                }
                if (sample == "null") throw new TimeoutException("Animation sample did not finish.");
                await Navigate(() => core.Navigate("edge://gpu"));
                string gpu = "";
                for (var i = 0; i < 40; i++)
                {
                    var raw = await core.ExecuteScriptAsync("""
                        (()=>{function read(node){
                          if(node.nodeType===Node.TEXT_NODE)return node.textContent;
                          if(['STYLE','SCRIPT'].includes(node.nodeName))return '';
                          let t=[...node.childNodes].map(read).join('');
                          if(node.shadowRoot)t+='\n'+read(node.shadowRoot);
                          if(['TR','LI','DIV','P','H3','H4'].includes(node.nodeName))t+='\n';
                          return t;
                        }return read(document.body);})()
                        """);
                    gpu = JsonSerializer.Deserialize<string>(raw) ?? "";
                    if (gpu.Contains("ANGLE") && !gpu.Contains("Loading...")) break;
                    await Task.Delay(250);
                }
                await File.WriteAllTextAsync(Path.Combine(output, "gpu.txt"), gpu);
                var report = new { requestedBackend = backend, runtime = environment.BrowserVersionString,
                    arguments = options.AdditionalBrowserArguments, gpuReportAvailable = gpu.Contains("ANGLE"),
                    renderer = JsonSerializer.Deserialize<JsonElement>(renderer),
                    canvas2d = JsonSerializer.Deserialize<JsonElement>(sample),
                    limitation = "Synthetic Canvas2D requestAnimationFrame sample in WinForms. Not actual presented frames, WinUI composition or live game skill timing." };
                var json = JsonSerializer.Serialize(report, new JsonSerializerOptions { WriteIndented = true });
                await File.WriteAllTextAsync(Path.Combine(output, "report.json"), json);
                Console.WriteLine(json);
                Console.WriteLine("GPU report: " + Path.Combine(output, "gpu.txt"));
            }
            catch (Exception ex) { Console.Error.WriteLine(ex); Environment.ExitCode = 1; }
            finally { form.Close(); }
        };
        Application.Run(form);
    }
}
