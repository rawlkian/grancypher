using System.Text.Json;
using System.Net;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Text;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

internal static class Program
{
    [STAThread]
    private static void Main(string[] args)
    {
        if (args.Length != 1) throw new ArgumentException("Provide the Tarou extension folder.");
        CheckProjection();
        CheckHandlerFormats();
        CheckPreparationUpgrade();
        ApplicationConfiguration.Initialize();
        var temp = Path.Combine(Path.GetTempPath(), "Grancypher-Tarou-Probe-" + Guid.NewGuid().ToString("N"));
        var folder = Path.Combine(temp, "extension");
        Copy(args[0], folder);
        // An installed folder can contain several historical host patches.
        // Exercise preparation from its recoverable original in this test copy.
        var originalBackup = Path.Combine(folder, "background.js.grancypher-backup");
        if (File.Exists(originalBackup)) File.Copy(originalBackup, Path.Combine(folder, "background.js"), true);
        TarouCompatibilityService.Prepare(new BrowserExtensionEntry { Name = "Tarou", FolderPath = folder });
        var prepared = File.ReadAllText(Path.Combine(folder, "background.js"));
        if (prepared.Contains("/* Grancypher WebSocket bridge v1 */") ||
            prepared.Contains("/* Grancypher WebSocket bridge v2 */") ||
            prepared.Contains("/* Grancypher WebSocket bridge v3 */") ||
            !prepared.Contains("/* Grancypher WebSocket bridge v4 */")) throw new Exception("Legacy bridge was not upgraded");
        TarouCompatibilityService.Prepare(new BrowserExtensionEntry { Name = "Tarou", FolderPath = folder });
        if (prepared != File.ReadAllText(Path.Combine(folder, "background.js"))) throw new Exception("Bridge installed twice");
        Console.WriteLine("Diagnostic folder: " + temp);
        Application.Run(new ProbeForm(folder, Path.Combine(temp, "profile")));
    }

    private static void Copy(string source, string target)
    {
        Directory.CreateDirectory(target);
        foreach (var file in Directory.GetFiles(source)) File.Copy(file, Path.Combine(target, Path.GetFileName(file)));
        foreach (var directory in Directory.GetDirectories(source)) Copy(directory, Path.Combine(target, Path.GetFileName(directory)));
    }

    private static void CheckHandlerFormats()
    {
        foreach (var handler in new[] { "oldFunction", "b.handleWsPayloadJson", "$battle.handlers.ws" })
        {
            var source = $"p.substring(0,2)===`42`&&{handler}(JSON.parse(p.substring(2))[1])";
            if (TarouCompatibilityService.FindWebSocketHandler(source) != handler)
                throw new Exception("WebSocket handler detection failed: " + handler);
            if (TarouCompatibilityService.FindWebSocketHandler(source + ";" + source) is not null)
                throw new Exception("Ambiguous handlers must not be patched");
        }
        if (TarouCompatibilityService.FindWebSocketHandler("unknown future format") is not null)
            throw new Exception("Unknown handler must not be patched");
        Console.WriteLine("PASS: old function and 4.x method handlers; unknown/ambiguous formats rejected");
    }

    private static void CheckPreparationUpgrade()
    {
        var folder = Path.Combine(Path.GetTempPath(), "Grancypher-Tarou-Upgrade-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        var path = Path.Combine(folder, "background.js");
        var entry = new BrowserExtensionEntry { Name = "Tarou", FolderPath = folder };
        foreach (var handler in new[] { "oldFunction", "b.handleWsPayloadJson" })
        foreach (var version in new[] { 0, 1, 2, 3 })
        {
            var source = $"p.substring(0,2)===`42`&&{handler}(JSON.parse(p.substring(2))[1]);" +
                (version == 0 ? "chrome.debugger.attach(t,`1.3`);chrome.debugger.sendCommand(t,`Network.enable`);" :
                    "__grancypherTarouDebuggerAttach(t,`1.3`);__grancypherTarouDebuggerSendCommand(t,`Network.enable`);" +
                    $"\n/* Grancypher WebSocket bridge v{version} */\nconst obsoleteBridge = true;");
            File.WriteAllText(path, source);
            TarouCompatibilityService.Prepare(entry);
            var prepared = File.ReadAllText(path);
            if (prepared.Contains("obsoleteBridge") ||
                prepared.Split("/* Grancypher WebSocket bridge v4 */").Length != 2 ||
                !prepared.Contains(handler + "(snapshots)") ||
                !prepared.Contains("__grancypherTarouDebuggerSendCommand(t,`Network.enable`)") ||
                prepared.Contains("__grancypherTarouDebuggerAttach(t,`1.3`)") == false)
                throw new Exception("Bridge upgrade failed: " + handler + "/v" + version);
            TarouCompatibilityService.Prepare(entry);
            if (File.ReadAllText(path) != prepared) throw new Exception("Repeated preparation changed the worker");
        }
        const string unknown = "// unsupported future worker";
        File.WriteAllText(path, unknown);
        try { TarouCompatibilityService.Prepare(entry); throw new Exception("Unknown worker accepted"); }
        catch (InvalidDataException) { }
        if (File.ReadAllText(path) != unknown) throw new Exception("Unsupported worker modified");
        Console.WriteLine("PASS: fresh and v1/v2/v3 workers upgrade once for both handler formats; unsupported worker unchanged");
    }

    private static void CheckProjection()
    {
        foreach (var invalid in new[] { "2", "42invalid", "42{}", "42[]", "42[1,null]", "42[1,{\"chatAdd\":{}}]" })
            if (TarouCompatibilityService.ProjectBattleSnapshots(invalid) is not null) throw new Exception("Invalid packet forwarded");
        var projected = TarouCompatibilityService.ProjectBattleSnapshots("42[\"raid\",{\"bossUpdate\":{\"param\":{\"boss1_hp\":75}},\"uniqueGaugeUp\":{\"param\":{\"after_gauge\":7}},\"memberJoin\":{\"mvpList\":[]},\"chatAdd\":{\"content\":\"no duplicate\"}}]")!;
        using var json = JsonDocument.Parse(projected[2..]);
        var data = json.RootElement[1];
        if (!data.TryGetProperty("bossUpdate", out _) || !data.TryGetProperty("uniqueGaugeUp", out _) || !data.TryGetProperty("mvpUpdate", out _) ||
            data.TryGetProperty("memberJoin", out _) || data.TryGetProperty("chatAdd", out _)) throw new Exception("Snapshot projection incorrect");
        Console.WriteLine("PASS: malformed packet filtering, combined snapshots, no append-only event replay");
        var joined = TarouCompatibilityService.ProjectBattleSnapshots("42[\"raid\",{\"memberJoin\":{\"member\":{\"user_id\":\"late-player\"},\"mvpList\":[]}}]")!;
        using var joinJson = JsonDocument.Parse(joined[2..]);
        if (!joinJson.RootElement[1].TryGetProperty("memberJoin", out _) ||
            !joinJson.RootElement[1].TryGetProperty("mvpUpdate", out _)) throw new Exception("Member or contribution data lost");
        Console.WriteLine("PASS: member joins retain player data and contribution snapshots");
    }

    private sealed class ProbeForm : Form
    {
        private readonly WebView2 _view = new() { Dock = DockStyle.Fill };
        public ProbeForm(string folder, string profile)
        {
            ShowInTaskbar = false;
            Controls.Add(_view);
            Shown += async (_, _) =>
            {
                try
                {
                    var environment = await CoreWebView2Environment.CreateAsync(null, profile,
                        new CoreWebView2EnvironmentOptions { AreBrowserExtensionsEnabled = true });
                    await _view.EnsureCoreWebView2Async(environment);
                    var core = _view.CoreWebView2;
                    var extension = await core.Profile.AddBrowserExtensionAsync(folder);
                    var loaded = new TaskCompletionSource<bool>();
                    core.NavigationCompleted += (_, e) => loaded.TrySetResult(e.IsSuccess);
                    core.Navigate($"chrome-extension://{extension.Id}/src/views/sidePanel/main.html");
                    if (!await loaded.Task.WaitAsync(TimeSpan.FromSeconds(30))) throw new Exception("Panel failed to load.");
                    BrowserPopupService.Panel = core;
                    await CheckBridgeCallsAsync(core);
                    await core.ExecuteScriptAsync("""
                        chrome.storage.local.set({battleInfo:JSON.stringify({
                          bossInfo:{hp:100000,hpmax:100000,hpPercent:100,name:'Isolated Boss',battleId:'probe',
                            addition:{genesis:0},turn:1,timer:600,limitNum:30,fellow:1},
                          mvpInfo:[],memberInfo:[],chatList:[],buffInfo:{bossBuffs:[],playerBuffs:[]}
                        })}).then(()=>window.__seedReady=true);
                        """);
                    for (var i = 0; i < 100 && await core.ExecuteScriptAsync("window.__seedReady ?? false") != "true"; i++) await Task.Delay(100);
                    await Task.Delay(600);
                    using var game = new WebView2();
                    Controls.Add(game);
                    await game.EnsureCoreWebView2Async(environment);
                    try
                    {
                        await game.CoreWebView2.CallDevToolsProtocolMethodAsync("FedCm.enable", "{}");
                        Console.WriteLine("PASS: FedCM dialog observation can be enabled in the installed WebView2 runtime");
                    }
                    catch (Exception ex) { Console.WriteLine("FedCM dialog observation unavailable: " + ex.Message); }
                    await TarouCompatibilityService.RegisterAsync(game.CoreWebView2);
                    await TarouCompatibilityService.RegisterAsync(game.CoreWebView2);
                    game.CoreWebView2.SetVirtualHostNameToFolderMapping("game.granbluefantasy.jp",
                        Path.Combine(AppContext.BaseDirectory, "fixtures"), CoreWebView2HostResourceAccessKind.DenyCors);
                    var reserve = new TcpListener(IPAddress.Loopback, 0);
                    reserve.Start();
                    var port = ((IPEndPoint)reserve.LocalEndpoint).Port;
                    reserve.Stop();
                    using var listener = new HttpListener();
                    listener.Prefixes.Add($"http://127.0.0.1:{port}/");
                    listener.Start();
                    game.CoreWebView2.Navigate($"https://game.granbluefantasy.jp/socket.html?port={port}");
                    var request = await listener.GetContextAsync().WaitAsync(TimeSpan.FromSeconds(20));
                    var socketContext = await request.AcceptWebSocketAsync(null);
                    using var socket = socketContext.WebSocket;
                    await CheckSilentDebuggerAsync(core);
                    var packet = "42" + JsonSerializer.Serialize(new object[] { "raid", new {
                        mvpUpdate = new { mvpList = new[] { new { user_id = "grancypher-test", rank = 1, point = "123456789" } } }
                    } });
                    await socket.SendAsync(Encoding.UTF8.GetBytes(packet), WebSocketMessageType.Text, true, CancellationToken.None);
                    await WaitStateAsync(core, state => state.GetProperty("mvpInfo")[0].GetProperty("point").GetInt32() == 123456789, "contribution snapshot");
                    await SendAsync(socket, new {
                        bossUpdate = new { param = new { boss1_hp = "75000", boss1_condition = new { buff = Array.Empty<object>(), debuff = Array.Empty<object>() } } },
                        uniqueGaugeUp = new { param = new { after_gauge = 7 } }
                    });
                    await WaitStateAsync(core, state => state.GetProperty("bossInfo").GetProperty("hp").GetInt32() == 75000 &&
                        state.GetProperty("bossInfo").GetProperty("hpPercent").GetDouble() == 75 &&
                        state.GetProperty("bossInfo").GetProperty("addition").GetProperty("genesis").GetInt32() == 7,
                        "idle Boss HP, percent and special gauge update");
                    await SendAsync(socket, new { bossUpdate = new { param = new {
                        boss1_hp = "25000", boss1_condition = new { buff = new[] { new { status = "probe-buff" } }, debuff = Array.Empty<object>() }
                    } } });
                    await WaitStateAsync(core, state => state.GetProperty("bossInfo").GetProperty("hp").GetInt32() == 25000 &&
                        state.GetProperty("buffInfo").GetProperty("bossBuffs")[0].GetProperty("status").GetString() == "probe-buff",
                        "second idle HP and Boss status update");
                    var memberJoin = new {
                        member = new { user_id = "late-player", nickname = "Late Player", level = 250,
                            job_id = "100001", pc_attribute = 1, group_num = 1 },
                        mvpList = new[] { new { user_id = "late-player", rank = 2, point = "1000" } }
                    };
                    await SendAsync(socket, new { memberJoin });
                    await WaitStateAsync(core, state => state.GetProperty("memberInfo").GetArrayLength() == 1 &&
                        state.GetProperty("memberInfo")[0].GetProperty("userId").GetString() == "late-player" &&
                        state.GetProperty("memberInfo")[0].GetProperty("nickname").GetString() == "Late Player",
                        "late participant appears without refresh");
                    await SendAsync(socket, new { memberJoin,
                        mvpUpdate = new { mvpList = new[] { new { user_id = "late-player", rank = 1, point = "123456789" } } },
                        bossUpdate = new { param = new { boss1_hp = "20000",
                            boss1_condition = new { buff = Array.Empty<object>(), debuff = Array.Empty<object>() } } }
                    });
                    await WaitStateAsync(core, state => state.GetProperty("memberInfo").GetArrayLength() == 1 &&
                        state.GetProperty("bossInfo").GetProperty("hp").GetInt32() == 20000 &&
                        state.GetProperty("mvpInfo")[0].GetProperty("point").GetInt32() == 123456789,
                        "duplicate participant is not appended and does not block HP or contribution updates");
                    await SendAsync(socket, new { battleFinish = true });
                    await WaitStateAsync(core, state => state.GetProperty("bossInfo").GetProperty("hp").GetInt32() == 0 &&
                        state.GetProperty("bossInfo").GetProperty("hpPercent").GetDouble() == 0, "idle battle finish");
                    if (await game.CoreWebView2.ExecuteScriptAsync("window.actionCount") != "0") throw new Exception("Unexpected player input");
                    if (BrowserPopupService.Forwarded != 6) throw new Exception("Duplicate host registration/forwarding");
                    Console.WriteLine("PASS: zero player input; exactly one forwarding per snapshot");
                    var menuReady = new TaskCompletionSource<bool>();
                    game.CoreWebView2.ContextMenuRequested += (_, menu) => {
                        var tarouMenu = menu.MenuItems.FirstOrDefault(item => item.Name == "extension" && item.Label == "Tarou");
                        if (tarouMenu is not null && (tarouMenu.Children.Count == 0 ||
                            tarouMenu.Children.Any(item => item.Label is "开启侧边栏" or "开启窗口栏"))) {
                            menuReady.TrySetException(new Exception("Tarou window menu filter failed"));
                        } else {
                            Console.WriteLine("PASS: Tarou side panel and window menu entries removed");
                            menuReady.TrySetResult(true);
                        }
                        void PrintMenu(IList<CoreWebView2ContextMenuItem> items, string prefix) {
                            foreach (var item in items) {
                                Console.WriteLine($"MENU {prefix}{item.Name}: {item.Label} ({item.Kind})");
                                if (item.Kind == CoreWebView2ContextMenuItemKind.Submenu) PrintMenu(item.Children, prefix + "  ");
                            }
                        }
                        PrintMenu(menu.MenuItems, "");
                        menu.Handled = true;
                    };
                    await game.CoreWebView2.CallDevToolsProtocolMethodAsync("Input.dispatchMouseEvent", "{\"type\":\"mousePressed\",\"x\":10,\"y\":10,\"button\":\"right\",\"clickCount\":1}");
                    await game.CoreWebView2.CallDevToolsProtocolMethodAsync("Input.dispatchMouseEvent", "{\"type\":\"mouseReleased\",\"x\":10,\"y\":10,\"button\":\"right\",\"clickCount\":1}");
                    await menuReady.Task.WaitAsync(TimeSpan.FromSeconds(10));
                    await Task.Delay(1500);
                    await core.ExecuteScriptAsync("""
                        (async () => {
                          const result = {};
                          try { result.debuggerTargets = await chrome.debugger.getTargets(); }
                          catch (error) { result.debuggerError = String(error); }
                          result.tabs = await chrome.tabs.query({});
                          result.apiPresence = Object.fromEntries(['storage','webRequest','contextMenus','sidePanel','notifications','scripting','tabs','windows','action'].map(name=>[name,typeof chrome[name]]));
                          try { result.notificationPermission = await chrome.notifications.getPermissionLevel(); }
                          catch(error) { result.notificationPermission = String(error); }
                          try { result.windowInfo = await chrome.windows.getCurrent(); }
                          catch(error) { result.windowInfo = String(error); }
                          const [gameTab] = await chrome.tabs.query({url:['*://*.granbluefantasy.jp/*','*://gbf.game.mbga.jp/*']});
                          if (gameTab?.id) {
                            try { result.scripting = await chrome.scripting.executeScript({target:{tabId:gameTab.id},func:()=>({url:location.href,isolated:true})}); }
                            catch(error) { result.scripting = String(error); }
                            try { await chrome.sidePanel.setOptions({tabId:gameTab.id,path:'src/views/sidePanel/main.html',enabled:true}); result.sidePanelOptions='ok'; }
                            catch(error) { result.sidePanelOptions = String(error); }
                          } else { result.gameTab = 'No Chrome tab found for game WebView'; }
                          try { result.contexts = await chrome.runtime.getContexts({}); }
                          catch (error) { result.contexts = String(error); }
                          const tab = result.tabs.find(tab => tab.id != null);
                          if (tab) {
                            try {
                              await chrome.debugger.attach({tabId:tab.id}, '1.3');
                              await chrome.debugger.sendCommand({tabId:tab.id}, 'Network.enable');
                              result.attach = 'ok';
                              await chrome.debugger.detach({tabId:tab.id});
                            } catch (error) { result.attach = String(error); }
                          }
                          await new Promise(resolve => setTimeout(resolve, 1500));
                          result.storage = await chrome.storage.local.get(null);
                          window.__probeResult = result;
                        })().catch(error => window.__probeResult = {error:String(error)});
                        """);
                    for (var i = 0; i < 100; i++)
                    {
                        var result = await core.ExecuteScriptAsync("window.__probeResult ?? null");
                        if (result == "null") { await Task.Delay(100); continue; }
                        using var json = JsonDocument.Parse(result);
                        var root = json.RootElement;
                        var bridge = BrowserPopupService.Response;
                        var success = bridge?.Contains("true") == true && result.Contains("123456789");
                        Console.WriteLine(JsonSerializer.Serialize(new {
                            Runtime = environment.BrowserVersionString,
                            DebuggerError = root.TryGetProperty("debuggerError", out var error) ? error.GetString() : null,
                            Targets = root.TryGetProperty("debuggerTargets", out var targets) ? targets.ToString() : null,
                            Tabs = root.TryGetProperty("tabs", out var tabs) ? tabs.ToString() : null,
                            Attach = root.TryGetProperty("attach", out var attach) ? attach.ToString() : null,
                            Contexts = root.TryGetProperty("contexts", out var contexts) ? contexts.ToString() : null,
                            ApiPresence = root.GetProperty("apiPresence"),
                            NotificationPermission = root.GetProperty("notificationPermission"),
                            Scripting = root.GetProperty("scripting"),
                            SidePanelOptions = root.GetProperty("sidePanelOptions"),
                            WindowInfo = root.GetProperty("windowInfo"),
                            BridgeResponse = bridge, ContributionPersisted = result.Contains("123456789"),
                            Success = success
                        }, new JsonSerializerOptions { WriteIndented = true }));
                        Environment.ExitCode = success ? 0 : 1;
                        return;
                    }
                    throw new TimeoutException("Bridge probe timed out.");
                }
                catch (Exception ex) { Console.WriteLine(ex); Environment.ExitCode = 1; }
                finally { Close(); }
            };
        }

        private static Task SendAsync(WebSocket socket, object data) => socket.SendAsync(
            new ArraySegment<byte>(Encoding.UTF8.GetBytes("42" + JsonSerializer.Serialize(new object[] { "raid", data }))),
            WebSocketMessageType.Text, true, CancellationToken.None);

        private static async Task CheckSilentDebuggerAsync(CoreWebView2 core)
        {
            await core.ExecuteScriptAsync("(async()=>{" + TarouSilentDebuggerScript.Source + "\n" + """
                const attach = chrome.debugger.attach;
                const command = chrome.debugger.sendCommand;
                const scripting = chrome.scripting.executeScript;
                let nativeAttach = 0, nativeCommand = 0;
                try {
                  chrome.debugger.attach = async () => {nativeAttach++;};
                  chrome.debugger.sendCommand = async () => {nativeCommand++; return {native:true};};
                  const [tab] = await chrome.tabs.query({url:['https://game.granbluefantasy.jp/*']});
                  if (!tab) throw new Error('Isolated game tab missing');
                  const target = {tabId:tab.id};
                  // 4.x skips attach if the host has already attached this tab.
                  await __grancypherTarouDebuggerSendCommand(target,'Network.enable');
                  if (nativeAttach || nativeCommand) throw new Error('Direct Network.enable used native debugger');
                  await __grancypherTarouDebuggerAttach(target,'1.3');
                  await __grancypherTarouDebuggerSendCommand(target,'Network.enable');
                  if (nativeAttach || nativeCommand) throw new Error('WebView2 used native extension debugger');
                  try {await __grancypherTarouDebuggerSendCommand(target,'Runtime.evaluate',{}); throw new Error('Unexpected success');}
                  catch(e) {if(String(e).includes('Unexpected success')) throw e;}
                  if (nativeCommand) throw new Error('Unsupported host command reached native debugger');
                  // Ordinary Chrome still delegates to its native debugger API.
                  chrome.scripting.executeScript = async () => [{result:false}];
                  await __grancypherTarouDebuggerAttach(target,'1.3');
                  await __grancypherTarouDebuggerSendCommand(target,'Network.enable');
                  if (nativeAttach !== 1 || nativeCommand !== 1) throw new Error('Chrome delegation changed');
                  chrome.scripting.executeScript = async () => {throw new Error('Permission denied');};
                  try {await __grancypherTarouDebuggerAttach(target,'1.3'); throw new Error('Unexpected success');}
                  catch(e) {if(String(e).includes('Unexpected success')) throw e;}
                  try {await __grancypherTarouDebuggerSendCommand(target,'Network.enable'); throw new Error('Unexpected success');}
                  catch(e) {if(String(e).includes('Unexpected success')) throw e;}
                  if (nativeAttach !== 1 || nativeCommand !== 1) throw new Error('Failed detection used native debugger');
                  window.__silentDebuggerProbe = {ok:true};
                } catch(e) {window.__silentDebuggerProbe = {error:String(e)};}
                finally {
                  chrome.debugger.attach = attach;
                  chrome.debugger.sendCommand = command;
                  chrome.scripting.executeScript = scripting;
                }
                })();
                """);
            for (var i = 0; i < 100; i++)
            {
                var result = await core.ExecuteScriptAsync("window.__silentDebuggerProbe ?? null");
                if (result != "null")
                {
                    using var json = JsonDocument.Parse(result);
                    if (!json.RootElement.TryGetProperty("ok", out var ok) || !ok.GetBoolean()) throw new Exception(result);
                    Console.WriteLine("PASS: Tarou stays silent with browser flag off; native Chrome delegation preserved; failed detection never attaches");
                    return;
                }
                await Task.Delay(100);
            }
            throw new TimeoutException("Tarou silent debugger probe timed out");
        }

        private static async Task CheckBridgeCallsAsync(CoreWebView2 core)
        {
            foreach (var handler in new[] { "oldFunction", "battle.handleWsPayloadJson" })
            {
                var result = await core.ExecuteScriptAsync("(() => {" + """
                    const calls = [];
                    let listener;
                    const chrome = {runtime:{id:'isolated-extension',onMessage:{addListener(fn){listener=fn;}}}};
                    function oldFunction(payload) {calls.push(payload);}
                    const battle = {handleWsPayloadJson(payload) {
                      if (this !== battle) throw new Error('Method receiver lost');
                      calls.push(payload);
                    }};
                    """ + TarouCompatibilityService.BuildBridge(handler) + """
                    let reply;
                    const message = {type:'grancypher:tarou:websocket',payloadData:
                      '42["raid",{"memberJoin":{"member":{"user_id":"late"}},"bossUpdate":{"param":{"boss1_hp":75}}}]'};
                    listener(message,{id:'foreign-extension'},r=>reply=r);
                    if (calls.length || reply) throw new Error('Foreign sender accepted');
                    listener(message,{id:chrome.runtime.id},r=>reply=r);
                    if (!reply?.ok || calls.length !== 2 || !calls[0].memberJoin ||
                        calls[0].bossUpdate || !calls[1].bossUpdate || calls[1].memberJoin)
                      throw new Error('Member/snapshot dispatch changed');
                    return true;
                    })()
                    """);
                if (result != "true") throw new Exception("Bridge dispatch failed: " + handler);
            }
            Console.WriteLine("PASS: legacy and method bridge dispatch, method receiver preserved, sender isolation");
        }

        private static async Task WaitStateAsync(CoreWebView2 core, Func<JsonElement, bool> predicate, string description)
        {
            for (var i = 0; i < 100; i++)
            {
                await core.ExecuteScriptAsync("chrome.storage.local.get('battleInfo').then(data=>window.__battleProbe=JSON.parse(data.battleInfo||'{}'));");
                await Task.Delay(100);
                var raw = await core.ExecuteScriptAsync("window.__battleProbe ?? null");
                if (raw == "null") continue;
                using var json = JsonDocument.Parse(raw);
                try { if (predicate(json.RootElement)) { Console.WriteLine("PASS: " + description); return; } }
                catch (Exception ex) when (ex is KeyNotFoundException or IndexOutOfRangeException or InvalidOperationException) { }
            }
            throw new TimeoutException(description);
        }
    }
}

namespace GranblueBrowser.Services
{
    internal static class AppServices
    {
        public static void Log(string message) => Console.WriteLine(message);
    }
    internal static class BrowserPopupService
    {
        public static CoreWebView2? Panel;
        public static string? Response;
        public static int Forwarded;
        public static async Task ForwardTarouWebSocketAsync(string payload)
        {
            Forwarded++;
            var message = JsonSerializer.Serialize(new { type = TarouCompatibilityService.MessageType, payloadData = payload });
            await Panel!.ExecuteScriptAsync($"chrome.runtime.sendMessage({message}).then(result => window.__bridgeResponse = result);");
            for (var i = 0; i < 30; i++)
            {
                Response = await Panel.ExecuteScriptAsync("window.__bridgeResponse ?? null");
                if (Response != "null") return;
                await Task.Delay(100);
            }
        }
    }
}
