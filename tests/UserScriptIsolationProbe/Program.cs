using System.Text;
using System.Text.Json;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

internal static class Program
{
    [STAThread]
    static void Main(string[] args)
    {
        ApplicationConfiguration.Initialize();
        using var form = new ProbeForm(args.Single());
        Application.Run(form);
        if (form.Error is not null) { Console.Error.WriteLine(form.Error); Environment.ExitCode = 1; }
    }
}

internal sealed class ProbeForm : Form
{
    private readonly WebView2 _view = new() { Dock = DockStyle.Fill };
    private readonly string _root = Path.Combine(Path.GetTempPath(), "Grancypher-ScriptIsolation-" + Guid.NewGuid().ToString("N"));
    public Exception? Error;
    public ProbeForm(string scriptPath)
    {
        Controls.Add(_view);
        ShowInTaskbar = false;
        WindowState = FormWindowState.Minimized;
        Shown += async (_, _) => { try { await RunAsync(scriptPath); } catch (Exception e) { Error = e; } finally { Close(); } };
    }
    private async Task RunAsync(string scriptPath)
    {
        Directory.CreateDirectory(_root);
        var source = await File.ReadAllTextAsync(scriptPath);
        var fixture = Path.Combine(_root, "raid-filter.user.js");
        await File.WriteAllTextAsync(fixture, source);
        var script = await UserScriptService.LoadFileAsync(fixture);
        await UserScriptService.PrepareAsync(script);
        var environment = await CoreWebView2Environment.CreateAsync(null, Path.Combine(_root, "browser"));
        await _view.EnsureCoreWebView2Async(environment);
        var core = _view.CoreWebView2;
        var menus = new List<string>();
        core.WebMessageReceived += (_, e) => { try { menus.Add(e.TryGetWebMessageAsString()); } catch (ArgumentException) { } };
        core.AddWebResourceRequestedFilter("https://game.granbluefantasy.jp/*", CoreWebView2WebResourceContext.All);
        core.WebResourceRequested += (_, e) => e.Response = core.Environment.CreateWebResourceResponse(
            new MemoryStream(Encoding.UTF8.GetBytes(e.Request.Uri.Contains("fixture.js") ? Setup : Html)), 200, "OK",
            "Content-Type: " + (e.Request.Uri.Contains("fixture.js") ? "text/javascript" : "text/html") + "; charset=utf-8");
        var ids = await UserScriptService.RegisterAsync(core, [script]);
        Assert(ids.Count == 1, "The real script did not register");
        foreach (var mode in new[] { "plain", "amd", "commonjs" })
        {
            menus.Clear();
            var ready = new TaskCompletionSource<bool>();
            void Completed(object? sender, CoreWebView2NavigationCompletedEventArgs e) => ready.TrySetResult(e.IsSuccess);
            core.NavigationCompleted += Completed;
            try { core.Navigate($"https://game.granbluefantasy.jp/{mode}#quest/assist"); Assert(await ready.Task.WaitAsync(TimeSpan.FromSeconds(15)), "Fixture navigation failed"); }
            finally { core.NavigationCompleted -= Completed; }
            await Task.Delay(300);
            var result = await core.ExecuteScriptAsync("({gameGlobals:window.jQuery===gameJQuery&&window.$===gameDollar,amd:amdDefinitions.map(x=>x.name),exportsIntact:!window.module||module.exports===gameExports,filterOpacity:document.querySelector('#raid').style.opacity,menu:document.querySelector('#GRF-setting')!==null})");
            Console.WriteLine(mode + ": " + result);
            using var data = JsonDocument.Parse(result);
            Assert(data.RootElement.GetProperty("gameGlobals").GetBoolean(), "@require replaced the game's jQuery globals");
            Assert(data.RootElement.GetProperty("amd").GetArrayLength() == 0, "@require registered jquery in the game's AMD loader");
            Assert(data.RootElement.GetProperty("exportsIntact").GetBoolean(), "@require replaced the page's CommonJS export");
            Assert(menus.Any(x => x.StartsWith("grancypher:userscript-menu:add:")), "The real raid filter did not register its control-panel command");
            await core.ExecuteScriptAsync("document.querySelector('#prt-search-list').append(document.querySelector('#raid').cloneNode(true))");
            await Task.Delay(100);
            Assert(await core.ExecuteScriptAsync("document.querySelector('#raid').style.opacity==='0.2'") == "true", "The real raid filter did not run with its private jQuery");
            var command = menus.Single(x => x.StartsWith("grancypher:userscript-menu:add:"));
            using var info = JsonDocument.Parse(command["grancypher:userscript-menu:add:".Length..]);
            core.PostWebMessageAsJson(JsonSerializer.Serialize(new { type="grancypher:userscript-menu:invoke", scriptId=script.Id, commandId=info.RootElement.GetProperty("commandId").GetString() }));
            await Task.Delay(100);
            Assert(await core.ExecuteScriptAsync("document.querySelector('#GRF-setting')!==null") == "true", "The real script's control panel did not open");
            Console.WriteLine("PASS: " + mode + " keeps page loaders intact, filters raids and opens the real script's menu");
        }
        foreach (var id in ids) core.RemoveScriptToExecuteOnDocumentCreated(id);
        script.Source = source.Replace("// ==/UserScript==", "// @require https://example.invalid/helper.js\n// ==/UserScript==") +
            "\nif (dependencyHelper.answer === 42 && define === window.define) chrome.webview.postMessage('mixed-dependencies-ok');";
        script.Requires.Add(new UserScriptRequire { Address="https://example.invalid/helper.js", Source="var dependencyHelper={answer:42};" });
        await File.WriteAllTextAsync(fixture, script.Source);
        ids = await UserScriptService.RegisterAsync(core, [script]);
        menus.Clear();
        await NavigateAsync(core, "amd");
        Assert(menus.Contains("mixed-dependencies-ok"), "Isolation hid another dependency or the page API from the userscript");
        foreach (var id in ids) core.RemoveScriptToExecuteOnDocumentCreated(id);
        Console.WriteLine("PASS: other dependency variables and page define remain accessible to the userscript");
        // An error after jQuery has initialized must still restore page globals,
        // and both execution and menu errors must reach the native diagnostic channel.
        script.Requires[0].Source += "\nthrow new Error('dependency failure fixture');";
        ids = await UserScriptService.RegisterAsync(core, [script]);
        menus.Clear();
        await NavigateAsync(core, "amd");
        Assert(await core.ExecuteScriptAsync("window.jQuery===gameJQuery&&window.$===gameDollar&&amdDefinitions.length===0") == "true",
            "A failed dependency left the page globals or module loader changed");
        Assert(menus.Any(x => x.StartsWith("grancypher:userscript-error:") && x.Contains("dependency failure fixture") && x.Contains("execution")),
            "Dependency execution failure did not reach the native log channel");
        foreach (var id in ids) core.RemoveScriptToExecuteOnDocumentCreated(id);
        script.Requires.Clear();
        script.Source = "// ==UserScript==\n// @name Menu error fixture\n// @match https://game.granbluefantasy.jp/*\n// @run-at document-end\n// ==/UserScript==\nGM_registerMenuCommand('error',()=>{throw new Error('menu failure fixture');});";
        await File.WriteAllTextAsync(fixture, script.Source);
        ids = await UserScriptService.RegisterAsync(core, [script]);
        menus.Clear();
        await NavigateAsync(core, "plain");
        core.PostWebMessageAsJson(JsonSerializer.Serialize(new { type="grancypher:userscript-menu:invoke", scriptId=script.Id, commandId="1" }));
        await Task.Delay(100);
        Assert(menus.Any(x => x.StartsWith("grancypher:userscript-error:") && x.Contains("menu failure fixture") && x.Contains("menu")),
            "Menu failure did not reach the native log channel");
        foreach (var id in ids) core.RemoveScriptToExecuteOnDocumentCreated(id);
        Console.WriteLine("PASS: failed dependency restores page state; execution and menu errors reach native diagnostics");
        _view.Dispose();
        Console.WriteLine("Isolated artifacts: " + _root);
    }
    private static async Task NavigateAsync(CoreWebView2 core, string mode)
    {
        var ready = new TaskCompletionSource<bool>();
        void Completed(object? sender, CoreWebView2NavigationCompletedEventArgs e) => ready.TrySetResult(e.IsSuccess);
        core.NavigationCompleted += Completed;
        try { core.Navigate($"https://game.granbluefantasy.jp/{mode}?fixture={Guid.NewGuid():N}#quest/assist"); Assert(await ready.Task.WaitAsync(TimeSpan.FromSeconds(15)), "Fixture navigation failed"); }
        finally { core.NavigationCompleted -= Completed; }
        await Task.Delay(300);
    }
    private static void Assert(bool value, string message) { if (!value) throw new Exception(message); }
    private const string Html = """
        <!doctype html><html><head><script src="/fixture.js"></script></head><body>
        <div id="wrapper"><div class="contents"><div id="prt-search-switch"><div class="prt-search-switch-wrapper"><div class="btn-search-switch active" data-slot="1"></div></div></div>
        <div id="prt-search-list"><div id="raid"><div class="prt-raid-gauge-inner" style="width: 90%;"></div><div class="prt-flees-in">7/30</div></div></div></div></div>
        <div id="pop"></div></body></html>
        """;
    private const string Setup = """
        window.gameJQuery=function GameJQuery(){};gameJQuery.fn={gamePlugin:true};window.gameDollar=function GameDollar(){};
        window.jQuery=gameJQuery;window.$=gameDollar;window.amdDefinitions=[];
        if(location.pathname==='/amd'){window.define=(name,deps,factory)=>amdDefinitions.push({name,factory});define.amd={};}
        if(location.pathname==='/commonjs'){window.gameExports={gamePlugin:true};window.module={exports:gameExports};}
        """;
}

namespace GranblueBrowser.Services
{
    internal static class AppServices
    {
        public static void Log(string message) => Console.WriteLine(message);
    }
}
