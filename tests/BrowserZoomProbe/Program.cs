using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

internal static class Program
{
    [STAThread]
    private static void Main()
    {
        ApplicationConfiguration.Initialize();
        using var form = new Form { Text = "Offline zoom probe", Width = 600, Height = 400 };
        using var view = new WebView2 { Dock = DockStyle.Fill };
        form.Controls.Add(view);
        form.Shown += async (_, _) =>
        {
            try
            {
                var path = Path.Combine(Path.GetTempPath(), "Grancypher-ZoomProbe-" + Guid.NewGuid().ToString("N"));
                await view.EnsureCoreWebView2Async(await CoreWebView2Environment.CreateAsync(null, path));
                var core = view.CoreWebView2;
                core.Settings.IsZoomControlEnabled = false;
                var messages = new List<string>();
                core.WebMessageReceived += (_, e) => messages.Add(e.TryGetWebMessageAsString());
                async Task Navigate()
                {
                    var done = new TaskCompletionSource();
                    void Completed(object? s, CoreWebView2NavigationCompletedEventArgs e) => done.TrySetResult();
                    core.NavigationCompleted += Completed;
                    try
                    {
                        core.NavigateToString("<!doctype html><title>Offline game fixture</title><div id='mobage-game-container'><div id='wrapper' style='width:320px'>No game, no network</div></div>");
                        await done.Task.WaitAsync(TimeSpan.FromSeconds(15));
                    }
                    finally { core.NavigationCompleted -= Completed; }
                }
                async Task Check(string expression, string label)
                {
                    if (await core.ExecuteScriptAsync(expression) != "true") throw new Exception(label);
                    Console.WriteLine("PASS: " + label);
                }
                await Navigate(); // Deliberately omit document-start injection on initial load.
                await Check("!window.__grancypherZoom", "missing initial injection reproduced on offline fixture");
                await core.ExecuteScriptAsync(BrowserZoomScript.Create(1.3));
                await core.ExecuteScriptAsync(BrowserZoomScript.Create(1.3));
                // DOM event only on isolated about:blank fixture, not OS mouse/keyboard input.
                await core.ExecuteScriptAsync("window.dispatchEvent(new WheelEvent('wheel',{ctrlKey:true,deltaY:-100,cancelable:true}))");
                await Task.Delay(100);
                await Check("window.__grancypherZoom.factor===1.4", "loaded-document repair enables zoom without navigating away");
                if (messages.Count != 1 || messages[0] != "grancypher:zoom:1.4") throw new Exception("Duplicate or missing zoom messages");
                Console.WriteLine("PASS: repeated repair installs only one wheel listener and one message");
                await core.ExecuteScriptAsync(BrowserZoomScript.Create(1.3));
                await Check("window.__grancypherZoom.factor===1.4", "repair does not reset live zoom to saved baseline");
                await core.AddScriptToExecuteOnDocumentCreatedAsync(BrowserZoomScript.Create(1.4));
                await Navigate();
                await core.ExecuteScriptAsync(BrowserZoomScript.Create(1.4));
                await Check("window.__grancypherZoom.factor===1.4", "document-start and loaded-document paths retain restored zoom");
                await core.ExecuteScriptAsync("document.open();document.write('<p>Rebuilt offline document</p>');document.close()");
                await core.ExecuteScriptAsync(BrowserZoomScript.Create(1.4));
                await core.ExecuteScriptAsync("window.dispatchEvent(new WheelEvent('wheel',{ctrlKey:true,deltaY:100,cancelable:true}))");
                await Check("window.__grancypherZoom.factor===1.3", "repair recovers listener after document replacement");
                await Navigate();
                await core.ExecuteScriptAsync("""
                    document.body.style.margin='0';
                    const container=document.getElementById('mobage-game-container');
                    container.style.width='321.026px';
                    container.style.zoom='1';
                    document.documentElement.style.setProperty('zoom','130%','important');
                    // Model util/touch's boundary expression with zero margins/padding.
                    window.readBoundary=()=>{
                        const bounds=container.getBoundingClientRect();
                        const style=getComputedStyle(container);
                        const limit=(bounds.left+parseFloat(style.width))*parseFloat(style.zoom);
                        return {right:bounds.right,limit};
                    };
                    """);
                await Check("(()=>{const b=readBoundary();return b.right>416&&b.limit<322&&346<b.right&&346>b.limit})()",
                    "live-map boundary reproduced: CSS root zoom displays x=346 but the desktop touch bridge rejects it");
                await core.ExecuteScriptAsync("document.documentElement.style.setProperty('zoom','100%','important')");
                view.ZoomFactor = 1.3;
                await Task.Delay(150);
                await Check("(()=>{const b=readBoundary();const x=346/1.3;return x<b.limit&&x<b.right})()",
                    "native browser zoom keeps the same physical click inside both canvas and bridge bounds");
                view.ZoomFactor = 1;
                await GameInputBoundaryProbe.RunAsync(core);
                Console.WriteLine("All offline zoom probes passed.");
            }
            catch (Exception ex) { Console.WriteLine(ex); Environment.ExitCode = 1; }
            finally { form.Close(); }
        };
        Application.Run(form);
    }
}
