using System.Text.Json;
using System.Text.Json.Nodes;
using GranblueBrowser.Models;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

// Named Chromium isolated worlds provide separate globals for each extension
// and world ID, while sharing the page's DOM. The binding never executes messages
// from a page's default world or from an unrelated extension.
internal sealed class ExtensionUserScriptRuntime
{
    private sealed record Configuration(BrowserExtensionEntry Entry, string StatePath, JsonObject State);
    private sealed class ViewState(CoreWebView2 core)
    {
        public CoreWebView2 Core { get; } = core;
        public List<string> Registrations { get; } = [];
        public Dictionary<int, (string World, string Frame)> Contexts { get; } = [];
        public HashSet<string> Bindings { get; } = [];
        public string Marker { get; } = Guid.NewGuid().ToString("N");
        public Dictionary<string, int> DefaultContexts { get; } = [];
    }
    private readonly Dictionary<string, Configuration> _configurations = [];
    private readonly Dictionary<string, (Configuration Configuration, string WorldId)> _worlds = [];
    private readonly List<ViewState> _views = [];
    private readonly Dictionary<string, (ViewState View, int Context, BrowserExtensionEntry Entry, string WorldId)> _ports = [];
    private readonly SemaphoreSlim _gate = new(1, 1);
    private const string Binding = "grancypherUserScriptBridge";
    public Func<BrowserExtensionEntry, JsonElement, Task<JsonElement>>? NativeMessage { get; set; }

    public void UnregisterView(CoreWebView2 core)
    {
        var view = _views.FirstOrDefault(x => x.Core == core);
        if (view is null) return;
        _views.Remove(view);
        ClosePorts(view);
    }

    private void ClosePorts(ViewState view, int? context = null)
    {
        foreach (var id in _ports.Where(x => x.Value.View == view && (context is null || x.Value.Context == context)).Select(x => x.Key).ToArray())
        {
            var entry = _ports[id].Entry;
            _ports.Remove(id);
            _ = DisconnectNativePortAsync(entry, id);
        }
    }

    private async Task DisconnectNativePortAsync(BrowserExtensionEntry entry, string id)
    {
        if (NativeMessage is null || !Allowed(entry)) return;
        try
        {
            using var request = JsonDocument.Parse(JsonSerializer.Serialize(new { operation = "disconnect", portId = id }));
            await NativeMessage(entry, request.RootElement.Clone());
        }
        catch (Exception ex) { if (Allowed(entry)) AppServices.Log($"User script port cleanup: {ex.Message}"); }
    }

    public async Task RegisterViewAsync(CoreWebView2 core)
    {
        await _gate.WaitAsync();
        try { await RegisterViewCoreAsync(core); }
        catch { UnregisterView(core); throw; }
        finally { _gate.Release(); }
    }

    private async Task RegisterViewCoreAsync(CoreWebView2 core)
    {
        if (_views.Any(x => x.Core == core)) return;
        var view = new ViewState(core);
        _views.Add(view);
        core.GetDevToolsProtocolEventReceiver("Runtime.executionContextCreated").DevToolsProtocolEventReceived += async (_, args) =>
        {
            if (!_views.Contains(view)) return;
            using var document = JsonDocument.Parse(args.ParameterObjectAsJson);
            var context = document.RootElement.GetProperty("context");
            var name = context.GetProperty("name").GetString() ?? string.Empty;
            var frame = context.TryGetProperty("auxData", out var auxiliary) && auxiliary.TryGetProperty("frameId", out var id)
                ? id.GetString() ?? string.Empty : string.Empty;
            if (auxiliary.ValueKind == JsonValueKind.Object && auxiliary.TryGetProperty("isDefault", out var isDefault) && isDefault.GetBoolean())
            {
                view.DefaultContexts[frame] = context.GetProperty("id").GetInt32();
                try
                {
                    await core.CallDevToolsProtocolMethodAsync("Runtime.evaluate", JsonSerializer.Serialize(new
                    {
                        expression = "globalThis.__grancypherUserScriptTarget=" + JsonSerializer.Serialize(view.Marker + ":" + frame),
                        contextId = context.GetProperty("id").GetInt32()
                    }));
                }
                catch { }
            }
            if (!name.StartsWith("Grancypher.UserScript.", StringComparison.Ordinal)) return;
            view.Contexts[context.GetProperty("id").GetInt32()] = (name, frame);
        };
        core.GetDevToolsProtocolEventReceiver("Runtime.executionContextDestroyed").DevToolsProtocolEventReceived += (_, args) =>
        {
            using var document = JsonDocument.Parse(args.ParameterObjectAsJson);
            var id = document.RootElement.GetProperty("executionContextId").GetInt32();
            view.Contexts.Remove(id);
            foreach (var frame in view.DefaultContexts.Where(x => x.Value == id).Select(x => x.Key).ToArray()) view.DefaultContexts.Remove(frame);
            ClosePorts(view, id);
        };
        core.GetDevToolsProtocolEventReceiver("Runtime.executionContextsCleared").DevToolsProtocolEventReceived += (_, _) => { ClosePorts(view); view.Contexts.Clear(); view.DefaultContexts.Clear(); };
        core.GetDevToolsProtocolEventReceiver("Runtime.bindingCalled").DevToolsProtocolEventReceived += async (_, args) =>
            await OnBindingAsync(view, args.ParameterObjectAsJson);
        await core.CallDevToolsProtocolMethodAsync("Runtime.enable", "{}");
        await core.CallDevToolsProtocolMethodAsync("Page.enable", "{}");
        await RebuildViewAsync(view);
    }

    public async Task ConfigureAsync(BrowserExtensionEntry entry, string folder)
    {
        await _gate.WaitAsync();
        try { await ConfigureCoreAsync(entry, folder); }
        finally { _gate.Release(); }
    }

    private async Task ConfigureCoreAsync(BrowserExtensionEntry entry, string folder)
    {
        if (!_configurations.ContainsKey(entry.Id))
        {
            var directory = Path.Combine(Path.GetDirectoryName(folder)!, "user-scripts");
            Directory.CreateDirectory(directory);
            var path = Path.Combine(directory, entry.Id + ".json");
            var state = File.Exists(path) ? JsonNode.Parse(await File.ReadAllTextAsync(path))!.AsObject()
                : new JsonObject { ["scripts"] = new JsonArray(), ["worlds"] = new JsonArray() };
            _configurations[entry.Id] = new Configuration(entry, path, state);
        }
        else ReplaceEntry(entry);
        await RebuildCoreAsync();
    }

    private void ReplaceEntry(BrowserExtensionEntry entry)
    {
        var previous = _configurations[entry.Id];
        if (ReferenceEquals(previous.Entry, entry)) return;
        previous.Entry.Enabled = previous.Entry.IsLoaded = false;
        var configuration = previous with { Entry = entry };
        _configurations[entry.Id] = configuration;
        foreach (var name in _worlds.Where(x => x.Value.Configuration.Entry.Id == entry.Id).Select(x => x.Key).ToArray())
            _worlds[name] = (configuration, _worlds[name].WorldId);
        foreach (var id in _ports.Where(x => x.Value.Entry.Id == entry.Id).Select(x => x.Key).ToArray())
        {
            var port = _ports[id];
            _ports[id] = (port.View, port.Context, entry, port.WorldId);
        }
    }

    public async Task SynchronizeEntriesAsync(IEnumerable<BrowserExtensionEntry> entries)
    {
        await _gate.WaitAsync();
        try
        {
            var current = entries.ToArray();
            foreach (var configuration in _configurations.Values.ToArray())
            {
                var entry = current.FirstOrDefault(x => x.Id == configuration.Entry.Id);
                if (entry is null) configuration.Entry.Enabled = configuration.Entry.IsLoaded = false;
                else ReplaceEntry(entry);
            }
            await RebuildCoreAsync();
        }
        finally { _gate.Release(); }
    }

    public async Task RebuildAsync()
    {
        await _gate.WaitAsync();
        try { await RebuildCoreAsync(); }
        finally { _gate.Release(); }
    }

    private async Task RebuildCoreAsync()
    {
        foreach (var view in _views.ToArray())
            foreach (var context in view.Contexts.ToArray())
            {
                if (!_worlds.TryGetValue(context.Value.World, out var world)) continue;
                var settings = world.Configuration.State["worlds"]!.AsArray().FirstOrDefault(w => (w?["worldId"]?.GetValue<string>() ?? "") == world.WorldId);
                var revoked = !Allowed(world.Configuration.Entry) || settings?["messaging"]?.GetValue<bool>() != true;
                try { await EvaluateInContextAsync(view.Core, context.Key, "globalThis.__grancypherUserScriptPermissionRevoked=" + (revoked ? "true" : "false")); }
                catch { } // A document may close while registrations are refreshed.
            }
        foreach (var id in _ports.Where(x => !Allowed(x.Value.Entry) ||
                     !_configurations.TryGetValue(x.Value.Entry.Id, out var configuration) ||
                     configuration.State["worlds"]!.AsArray().FirstOrDefault(w => (w?["worldId"]?.GetValue<string>() ?? "") == x.Value.WorldId)?["messaging"]?.GetValue<bool>() != true)
                 .Select(x => x.Key).ToArray())
        {
            var port = _ports[id];
            using var empty = JsonDocument.Parse("null");
            await DeliverPortAsync(id, empty.RootElement, true);
            _ = DisconnectNativePortAsync(port.Entry, id);
        }
        foreach (var view in _views.ToArray())
            try { await RebuildViewAsync(view); }
            catch when (!_views.Contains(view)) { }
    }

    private static bool Allowed(BrowserExtensionEntry entry) => entry.IsLoaded && entry.Enabled && entry.AllowUserScripts &&
        AppServices.Settings.Current.ChromeExtensionsEnabled;

    private async Task RebuildViewAsync(ViewState view)
    {
        foreach (var registration in view.Registrations)
            await view.Core.CallDevToolsProtocolMethodAsync("Page.removeScriptToEvaluateOnNewDocument", JsonSerializer.Serialize(new { identifier = registration }));
        view.Registrations.Clear();
        foreach (var configuration in _configurations.Values.Where(x => Allowed(x.Entry)))
        {
            var scripts = configuration.State["scripts"]!.AsArray().OfType<JsonObject>();
            foreach (var script in scripts)
            {
                var worldId = script["worldId"]?.GetValue<string>() ?? string.Empty;
                var main = script["world"]?.GetValue<string>() == "MAIN";
                var name = "Grancypher.UserScript." + configuration.Entry.Id + "." + Convert.ToHexString(System.Text.Encoding.UTF8.GetBytes(worldId));
                _worlds[name] = (configuration, worldId);
                if (!main && view.Bindings.Add(name))
                    await view.Core.CallDevToolsProtocolMethodAsync("Runtime.addBinding", JsonSerializer.Serialize(new { name = Binding, executionContextName = name }));
                var worlds = configuration.State["worlds"]!.AsArray().OfType<JsonObject>();
                var world = worlds.FirstOrDefault(x => (x["worldId"]?.GetValue<string>() ?? string.Empty) == worldId);
                var source = BuildSource(configuration.Entry, script, world, main);
                var parameters = new JsonObject { ["source"] = source };
                if (!main) parameters["worldName"] = name;
                using var response = JsonDocument.Parse(await view.Core.CallDevToolsProtocolMethodAsync("Page.addScriptToEvaluateOnNewDocument", parameters.ToJsonString()));
                view.Registrations.Add(response.RootElement.GetProperty("identifier").GetString()!);
            }
        }
    }

    public async Task<JsonNode?> ExecuteAsync(BrowserExtensionEntry entry, JsonElement request)
    {
        await _gate.WaitAsync();
        try { return await ExecuteCoreAsync(entry, request); }
        finally { _gate.Release(); }
    }

    private async Task<JsonNode?> ExecuteCoreAsync(BrowserExtensionEntry entry, JsonElement request)
    {
        if ((!entry.IsLoaded && !entry.IsLoading) || !entry.Enabled || !entry.AllowUserScripts || !AppServices.Settings.Current.ChromeExtensionsEnabled)
            throw new InvalidOperationException("User script permission is disabled");
        if (!_configurations.TryGetValue(entry.Id, out var configuration)) throw new InvalidOperationException("用户脚本运行环境尚未就绪。");
        var state = configuration.State;
        var scripts = state["scripts"]!.AsArray();
        var worlds = state["worlds"]!.AsArray();
        var operation = request.GetProperty("operation").GetString();
        if (operation == "execute") return await ExecuteImmediatelyAsync(configuration, request.GetProperty("injection"));
        if (operation == "sendToScripts") return await SendToScriptsAsync(configuration, request);
        var filter = request.TryGetProperty("filter", out var filterValue) ? JsonNode.Parse(filterValue.GetRawText()) : null;
        var ids = filter?["ids"] is JsonArray values ? values.Select(x => x!.GetValue<string>()).ToArray() : null;
        bool Selected(JsonNode? script) => ids is null || ids.Contains(script!["id"]!.GetValue<string>());
        if (operation == "getScripts") return new JsonArray(scripts.Where(Selected).Select(x => x!.DeepClone()).ToArray());
        if (operation == "getWorldConfigurations") return worlds.DeepClone();
        var before = (JsonObject)state.DeepClone();
        try
        {
            if (operation == "register" || operation == "update")
            {
                var incoming = JsonNode.Parse(request.GetProperty("scripts").GetRawText())!.AsArray();
                if (incoming.Any(x => x is not JsonObject)) throw new ArgumentException("Each script must be an object");
                var unique = new HashSet<string>();
                foreach (var node in incoming.OfType<JsonObject>())
                {
                    var id = node["id"]?.GetValue<string>() ?? string.Empty;
                    if (string.IsNullOrWhiteSpace(id) || id.StartsWith('_') || !unique.Add(id)) throw new ArgumentException("Invalid or duplicate user script id");
                    var existing = scripts.FirstOrDefault(x => x!["id"]!.GetValue<string>() == id);
                    if (operation == "register" && existing is not null) throw new ArgumentException("Duplicate user script id");
                    if (operation == "update" && existing is null) throw new ArgumentException("Unknown user script id");
                    var merged = existing is null ? (JsonObject)node.DeepClone() : (JsonObject)existing.DeepClone();
                    foreach (var property in node) merged[property.Key] = property.Value?.DeepClone();
                    Validate(merged);
                    if (existing is not null) scripts.Remove(existing);
                    scripts.Add(merged);
                }
            }
            else if (operation == "unregister")
            {
                foreach (var script in scripts.Where(Selected).ToArray()) scripts.Remove(script);
            }
            else if (operation is "configureWorld" or "resetWorldConfiguration")
            {
                var properties = JsonNode.Parse(request.GetProperty("properties").GetRawText())!.AsObject();
                var id = properties["worldId"]?.GetValue<string>() ?? string.Empty;
                if (id.StartsWith('_')) throw new ArgumentException("World IDs cannot start with an underscore");
                var existing = worlds.FirstOrDefault(x => (x!["worldId"]?.GetValue<string>() ?? string.Empty) == id);
                var merged = existing is null ? new JsonObject() : (JsonObject)existing.DeepClone();
                if (existing is not null) worlds.Remove(existing);
                if (operation == "configureWorld")
                {
                    foreach (var property in properties) merged[property.Key] = property.Value?.DeepClone();
                    worlds.Add(merged);
                }
            }
            else throw new ArgumentException("Unsupported user script operation");
            await RebuildCoreAsync();
            var temporary = configuration.StatePath + ".tmp";
            await File.WriteAllTextAsync(temporary, state.ToJsonString());
            File.Move(temporary, configuration.StatePath, true);
            return JsonValue.Create(true);
        }
        catch
        {
            state["scripts"] = before["scripts"]!.DeepClone();
            state["worlds"] = before["worlds"]!.DeepClone();
            await RebuildCoreAsync();
            throw;
        }
    }

    private static void Validate(JsonObject script)
    {
        if (script["matches"] is not JsonArray { Count: > 0 } matches || script["js"] is not JsonArray { Count: > 0 } sources)
            throw new ArgumentException("matches and js must not be empty");
        foreach (var match in ExtensionManifestPolicy.Strings(matches))
            if (!ExtensionManifestPolicy.IsValidMatchPattern(match)) throw new ArgumentException("Invalid match pattern");
        if (ExtensionManifestPolicy.Strings(matches).Count() != matches.Count) throw new ArgumentException("Match patterns must be strings");
        if (script["world"]?.GetValue<string>() is { } world && world is not ("USER_SCRIPT" or "MAIN")) throw new ArgumentException("Invalid world");
        if (script["worldId"]?.GetValue<string>() is { } worldId && (worldId.StartsWith('_') || script["world"]?.GetValue<string>() == "MAIN"))
            throw new ArgumentException("Invalid worldId");
        if (script["runAt"]?.GetValue<string>() is { } runAt && runAt is not ("document_start" or "document_end" or "document_idle")) throw new ArgumentException("Invalid runAt");
        foreach (var source in sources)
            if (source is not JsonObject || source["code"] is not JsonValue code || !code.TryGetValue<string>(out _)) throw new ArgumentException("Script source must contain code");
    }

    private static string BuildSource(BrowserExtensionEntry entry, JsonObject script, JsonObject? world, bool main)
    {
        var matches = ExtensionManifestPolicy.FilterHosts(ExtensionManifestPolicy.Strings(script["matches"]), entry).ToArray();
        var requested = ExtensionManifestPolicy.FilterHosts(entry.RequestedSites, entry).ToArray();
        var settings = new JsonObject
        {
            ["matches"] = JsonSerializer.SerializeToNode(matches), ["hosts"] = JsonSerializer.SerializeToNode(requested),
            ["excludeMatches"] = script["excludeMatches"]?.DeepClone() ?? new JsonArray(),
            ["includeGlobs"] = script["includeGlobs"]?.DeepClone() ?? new JsonArray(), ["excludeGlobs"] = script["excludeGlobs"]?.DeepClone() ?? new JsonArray(),
            ["allFrames"] = script["allFrames"]?.DeepClone() ?? JsonValue.Create(false),
            ["fallback"] = script["matchOriginAsFallback"]?.DeepClone() ?? JsonValue.Create(false),
            ["messaging"] = world?["messaging"]?.DeepClone() ?? JsonValue.Create(false),
            ["eval"] = JsonValue.Create(world?["csp"]?.GetValue<string>().Contains("'unsafe-eval'", StringComparison.Ordinal) == true),
            ["worldId"] = script["worldId"]?.DeepClone() ?? JsonValue.Create(string.Empty),
            ["extensionId"] = JsonValue.Create(entry.ExtensionId),
            ["runAt"] = script["runAt"]?.DeepClone() ?? JsonValue.Create("document_idle")
        };
        var source = string.Join("\n", script["js"]!.AsArray().Select(x => x!["code"]!.GetValue<string>()));
        var body = main ? source : "globalThis.__grancypherInitializeWorld(options);\n" + source;
        return """
            (()=>{
              const options=
            """ + settings.ToJsonString() + ";\n" + MatchBootstrap + (main ? "" : WorldBootstrap) + "\nconst run=()=>{\n" + body + "\n};\n" + """
              if(options.runAt==='document_start')run();
              else {
                const ready=()=>options.runAt==='document_idle' ? (globalThis.requestIdleCallback||setTimeout)(run) : run();
                if(document.readyState==='loading')document.addEventListener('DOMContentLoaded',ready,{once:true});else ready();
              }
            })();
            """;
    }

    private const string MatchBootstrap = """
        if(!options.allFrames && window.top!==window.self)return;
        let url=location.href;
        if(options.fallback && /^(about:|data:|blob:)/.test(url))url=document.referrer||url;
        const glob=(pattern,value)=>new RegExp('^'+pattern.replace(/[.+^${}()|[\]\\]/g,'\\$&').replace(/\*/g,'.*').replace(/\?/g,'.')+'$').test(value);
        const match=pattern=>{
          if(pattern==='<all_urls>')return /^(https?|file|ftp):/.test(url);
          const p=pattern.match(/^(\*|[a-z]+):\/\/([^/]*)(\/.*)$/);if(!p)return false;
          let u;try{u=new URL(url);}catch{return false;}
          const scheme=u.protocol.slice(0,-1),host=u.hostname.toLowerCase(),wanted=p[2].toLowerCase();
          if(p[1]==='*' ? !['http','https'].includes(scheme) : p[1]!==scheme)return false;
          if(wanted!=='*' && wanted!==host && !(wanted.startsWith('*.')&&(host===wanted.slice(2)||host.endsWith(wanted.slice(1)))))return false;
          return glob(p[3],u.pathname+u.search);
        };
        if(!options.matches.some(match)||!options.hosts.some(match)||options.excludeMatches.some(match))return;
        if(options.includeGlobs.length && !options.includeGlobs.some(p=>glob(p,url)))return;
        if(options.excludeGlobs.some(p=>glob(p,url)))return;
        """;

    private const string WorldBootstrap = """
        if(!globalThis.__grancypherInitializeWorld)globalThis.__grancypherInitializeWorld=options=>{
          if(globalThis.__grancypherWorldReady)return;globalThis.__grancypherWorldReady=true;
          const pending=new Map(),ports=new Map();let sequence=0;
          const event=()=>{const listeners=new Set();return {addListener:f=>listeners.add(f),removeListener:f=>listeners.delete(f),hasListener:f=>listeners.has(f),hasListeners:()=>!!listeners.size,emit:(...args)=>{for(const f of listeners)f(...args);}};};
          const invoke=(operation,data)=>new Promise((resolve,reject)=>{
            const requestId=String(++sequence);pending.set(requestId,{resolve,reject});
            grancypherUserScriptBridge(JSON.stringify({requestId,operation,...data}));
          });
          globalThis.__grancypherUserScriptReply=(id,value,error)=>{const request=pending.get(id);if(!request)return;pending.delete(id);error?request.reject(Error(error)):request.resolve(value);};
          globalThis.__grancypherUserScriptPort=(id,data,closed)=>{const port=ports.get(id);if(!port)return;if(closed){ports.delete(id);port.onDisconnect.emit(port);}else port.onMessage.emit(data,port);};
          const runtime={id:options.extensionId,
            getURL:path=>new URL(String(path||'').replace(/^\//,''),'chrome-extension://'+options.extensionId+'/').href};
          if(options.messaging){
            const listeners=new Set();
            runtime.onMessage={addListener:f=>listeners.add(f),removeListener:f=>listeners.delete(f),hasListener:f=>listeners.has(f),hasListeners:()=>!!listeners.size};
            globalThis.__grancypherDispatchUserScriptMessage=(message,sender)=>new Promise((resolve,reject)=>{
              let asynchronous=false,answered=false;
              const reply=value=>{if(!answered){answered=true;resolve(value);}};
              for(const listener of listeners){try{const value=listener(message,sender,reply);if(value===true)asynchronous=true;else if(value?.then){asynchronous=true;value.then(reply,reject);}}catch(error){reject(error);}}
              if(!asynchronous&&!answered)resolve(undefined);
            });
            runtime.sendMessage=(message,...args)=>{
              if(typeof message==='string' && message===options.extensionId)message=args.shift();
              const callback=typeof args.at(-1)==='function'?args.pop():null;
              const task=globalThis.__grancypherUserScriptPermissionRevoked ? Promise.reject(Error('User script permission is disabled')) : invoke('message',{message,worldId:options.worldId});
              if(!callback)return task;
              task.then(value=>callback(value),error=>{runtime.lastError={message:error.message};try{callback();}finally{delete runtime.lastError;}});
            };
            runtime.connect=(info={})=>{
              if(globalThis.__grancypherUserScriptPermissionRevoked)throw Error('User script permission is disabled');
              // randomUUID is restricted to secure contexts; GBF also serves HTTP.
              const id=Array.from(crypto.getRandomValues(new Uint8Array(16)),b=>b.toString(16).padStart(2,'0')).join(''),port={name:info.name||'',onMessage:event(),onDisconnect:event()};
              ports.set(id,port);
              const ready=invoke('connect',{portId:id,name:port.name,worldId:options.worldId});
              port.postMessage=message=>ready.then(()=>invoke('portMessage',{portId:id,message}));
              port.disconnect=()=>ready.then(()=>invoke('disconnect',{portId:id}));
              ready.catch(()=>{ports.delete(id);port.onDisconnect.emit(port);});return port;
            };
            runtime.getPlatformInfo=callback=>{
              const task=invoke('platformInfo',{});if(!callback)return task;task.then(callback);
            };
          }
          globalThis.chrome=options.messaging?{runtime,extension:{inIncognitoContext:false}}:undefined;
          globalThis.browser=globalThis.chrome;
          if(!options.eval){globalThis.eval=()=>{throw new EvalError('User script world CSP does not allow eval');};globalThis.Function=function(){throw new EvalError('User script world CSP does not allow Function');};}
        };
        """;

    private async Task OnBindingAsync(ViewState view, string json)
    {
        if (!_views.Contains(view)) return;
        string? requestId = null;
        string? connectingPort = null;
        int contextId = 0;
        try
        {
            using var document = JsonDocument.Parse(json);
            var called = document.RootElement;
            if (called.GetProperty("name").GetString() != Binding) return;
            contextId = called.GetProperty("executionContextId").GetInt32();
            if (!view.Contexts.TryGetValue(contextId, out var context) || !_worlds.TryGetValue(context.World, out var world)) return;
            using var payload = JsonDocument.Parse(called.GetProperty("payload").GetString()!);
            var request = payload.RootElement;
            requestId = request.GetProperty("requestId").GetString();
            var settings = world.Configuration.State["worlds"]!.AsArray().FirstOrDefault(x => (x?["worldId"]?.GetValue<string>() ?? "") == world.WorldId);
            if (!Allowed(world.Configuration.Entry) || settings?["messaging"]?.GetValue<bool>() != true)
                throw new InvalidOperationException("User script messaging permission is disabled");
            var message = JsonNode.Parse(request.GetRawText())!.AsObject();
            message["worldId"] = world.WorldId;
            message["sourceUrl"] = view.Core.Source;
            message["sourceMarker"] = view.Marker + ":" + context.Frame;
            var operation = request.GetProperty("operation").GetString();
            if (operation == "connect")
            {
                var id = request.GetProperty("portId").GetString()!;
                if (_ports.ContainsKey(id)) throw new InvalidOperationException("User script port already exists");
                _ports[id] = (view, contextId, world.Configuration.Entry, world.WorldId);
                connectingPort = id;
            }
            if (operation is "portMessage" or "disconnect")
            {
                var id = request.GetProperty("portId").GetString()!;
                if (!_ports.TryGetValue(id, out var owner) || owner.View != view || owner.Context != contextId)
                    throw new InvalidOperationException("User script port belongs to another execution context");
            }
            if (NativeMessage is null) throw new InvalidOperationException("Extension background bridge is unavailable");
            using var nativeRequest = JsonDocument.Parse(message.ToJsonString());
            var result = await NativeMessage(world.Configuration.Entry, nativeRequest.RootElement.Clone());
            if (operation == "disconnect") _ports.Remove(request.GetProperty("portId").GetString()!);
            await ReplyAsync(view, contextId, requestId, result, null);
        }
        catch (Exception ex)
        {
            if (connectingPort is not null && _ports.Remove(connectingPort, out var port))
                _ = DisconnectNativePortAsync(port.Entry, connectingPort);
            if (requestId is not null) try { await ReplyAsync(view, contextId, requestId, null, ex.Message); } catch { }
        }
    }

    private static async Task<string> ReplyAsync(ViewState view, int contextId, string? requestId, object? result, string? error) =>
        await view.Core.CallDevToolsProtocolMethodAsync("Runtime.evaluate", JsonSerializer.Serialize(new
        {
            expression = $"globalThis.__grancypherUserScriptReply({JsonSerializer.Serialize(requestId)},{JsonSerializer.Serialize(result)},{JsonSerializer.Serialize(error)})",
            contextId
        }));

    public async Task DeliverPortAsync(string id, JsonElement message, bool disconnected)
    {
        if (!_ports.TryGetValue(id, out var target)) return;
        if (disconnected) _ports.Remove(id);
        try
        {
            await target.View.Core.CallDevToolsProtocolMethodAsync("Runtime.evaluate", JsonSerializer.Serialize(new
            {
                expression = $"globalThis.__grancypherUserScriptPort({JsonSerializer.Serialize(id)},{message.GetRawText()},{(disconnected ? "true" : "false")})",
                contextId = target.Context
            }));
        }
        catch (Exception ex) { AppServices.Log($"User script port delivery failed: {ex.Message}"); }
    }

    internal static string BuildNativeMessageExpression(JsonElement request, string token) => $$"""
        (async()=>{
          const request={{request.GetRawText()}},token={{JsonSerializer.Serialize(token)}},packet='__grancypher_user_script_message_v1';
          if(request.operation==='resolveTarget')return chrome.scripting.executeScript({target:request.target,world:'MAIN',func:()=>globalThis.__grancypherUserScriptTarget});
          if(request.operation==='platformInfo')return chrome.runtime.getPlatformInfo();
          const tabs=await chrome.tabs.query({});
          const tab=tabs.find(t=>t.url===request.sourceUrl) || tabs.find(t=>t.active && !t.url?.startsWith('chrome-extension:')) || {};
          let sourceSender;
          if(request.operation==='message' || request.operation==='connect'){
            const frames=await chrome.scripting.executeScript({target:{tabId:tab.id,allFrames:true},world:'MAIN',func:()=>({marker:globalThis.__grancypherUserScriptTarget,url:location.href,origin:location.origin})});
            const frame=frames.find(f=>f.result?.marker===request.sourceMarker);
            if(!frame)throw Error('User script source document is no longer active');
            sourceSender={url:frame.result.url,origin:frame.result.origin,frameId:frame.frameId,documentId:frame.documentId};
          }
          globalThis.__grancypherUserPorts ||= new Map();
          const ports=globalThis.__grancypherUserPorts;
          if(request.operation==='message')return chrome.runtime.sendMessage({type:packet,data:request.message,worldId:request.worldId,sourceTab:tab,sourceUrl:sourceSender.url,sourceSender});
          if(request.operation==='connect'){
            const port=chrome.runtime.connect({name:packet+':'+encodeURIComponent(JSON.stringify({worldId:request.worldId,tab,sender:sourceSender}))+':'+request.name});
            ports.set(request.portId,port);
            const forward=(message,closed)=>chrome.webview.postMessage({type:'grancypher:userscript-port',token,portId:request.portId,message,closed});
            port.onMessage.addListener(message=>forward(message,false));
            port.onDisconnect.addListener(()=>{ports.delete(request.portId);forward(null,true);});
            return true;
          }
          const port=ports.get(request.portId);if(!port)throw Error('User script port is disconnected');
          if(request.operation==='portMessage'){port.postMessage(request.message);return true;}
          if(request.operation==='disconnect'){ports.delete(request.portId);port.disconnect();return true;}
          throw Error('Unsupported user script message operation');
        })()
        """;

    private async Task<JsonArray> ExecuteImmediatelyAsync(Configuration configuration, JsonElement injection)
    {
        if (!Allowed(configuration.Entry) || NativeMessage is null) throw new InvalidOperationException("User script permission is disabled");
        var target = injection.GetProperty("target");
        if (target.TryGetProperty("allFrames", out var all) && all.GetBoolean() && target.TryGetProperty("frameIds", out _))
            throw new ArgumentException("allFrames and frameIds cannot be combined");
        if (target.TryGetProperty("documentIds", out _) && target.TryGetProperty("frameIds", out _))
            throw new ArgumentException("documentIds and frameIds cannot be combined");
        using var resolve = JsonDocument.Parse(new JsonObject { ["operation"] = "resolveTarget", ["target"] = JsonNode.Parse(target.GetRawText()) }.ToJsonString());
        var frames = await NativeMessage(configuration.Entry, resolve.RootElement.Clone());
        var script = JsonNode.Parse(injection.GetRawText())!.AsObject();
        script["id"] = "immediate";
        script["matches"] = JsonSerializer.SerializeToNode(configuration.Entry.RequestedSites);
        script["runAt"] = "document_start";
        script["allFrames"] = true;
        Validate(script);
        var results = new JsonArray();
        foreach (var frame in frames.EnumerateArray())
        {
            var marker = frame.TryGetProperty("result", out var value) && value.ValueKind == JsonValueKind.String ? value.GetString() : null;
            var view = _views.FirstOrDefault(x => marker?.StartsWith(x.Marker + ":", StringComparison.Ordinal) == true);
            if (view is null) throw new InvalidOperationException("The target page is not managed by Grancypher");
            var frameId = marker![(view.Marker.Length + 1)..];
            var worldId = script["worldId"]?.GetValue<string>() ?? string.Empty;
            var name = script["world"]?.GetValue<string>() == "MAIN" ? string.Empty
                : "Grancypher.UserScript." + configuration.Entry.Id + "." + Convert.ToHexString(System.Text.Encoding.UTF8.GetBytes(worldId));
            int contextId;
            if (name.Length > 0)
            {
                _worlds[name] = (configuration, worldId);
                if (view.Bindings.Add(name)) await view.Core.CallDevToolsProtocolMethodAsync("Runtime.addBinding", JsonSerializer.Serialize(new { name = Binding, executionContextName = name }));
                using var context = JsonDocument.Parse(await view.Core.CallDevToolsProtocolMethodAsync("Page.createIsolatedWorld", JsonSerializer.Serialize(new { frameId, worldName = name })));
                contextId = context.RootElement.GetProperty("executionContextId").GetInt32();
                view.Contexts[contextId] = (name, frameId);
            }
            else
            {
                if (!view.DefaultContexts.TryGetValue(frameId, out contextId)) throw new InvalidOperationException("The target document is no longer active");
            }
            var world = configuration.State["worlds"]!.AsArray().OfType<JsonObject>().FirstOrDefault(x => (x["worldId"]?.GetValue<string>() ?? "") == worldId);
            var bootstrap = (JsonObject)script.DeepClone();
            bootstrap["js"] = new JsonArray(new JsonObject { ["code"] = "globalThis.__grancypherExecutionAllowed=true;" });
            await EvaluateInContextAsync(view.Core, contextId, "globalThis.__grancypherExecutionAllowed=false;");
            await EvaluateInContextAsync(view.Core, contextId, BuildSource(configuration.Entry, bootstrap, world, name.Length == 0));
            using var allowed = JsonDocument.Parse(await EvaluateInContextAsync(view.Core, contextId, "globalThis.__grancypherExecutionAllowed"));
            if (!allowed.RootElement.GetProperty("result").TryGetProperty("value", out var granted) || granted.ValueKind != JsonValueKind.True)
                throw new InvalidOperationException("Website permission is denied for the target frame");
            var code = string.Join("\n", script["js"]!.AsArray().Select(x => x!["code"]!.GetValue<string>()));
            using var evaluated = JsonDocument.Parse(await EvaluateInContextAsync(view.Core, contextId, code));
            var result = new JsonObject { ["frameId"] = JsonNode.Parse(frame.GetProperty("frameId").GetRawText()),
                ["documentId"] = frame.TryGetProperty("documentId", out var documentId) ? JsonNode.Parse(documentId.GetRawText()) : null };
            if (evaluated.RootElement.TryGetProperty("exceptionDetails", out var error))
                result["error"] = error.TryGetProperty("exception", out var exception) && exception.TryGetProperty("description", out var description)
                    ? description.GetString() : error.GetProperty("text").GetString();
            else if (evaluated.RootElement.GetProperty("result").TryGetProperty("value", out var output)) result["result"] = JsonNode.Parse(output.GetRawText());
            results.Add(result);
        }
        return results;
    }

    private async Task<JsonNode?> SendToScriptsAsync(Configuration configuration, JsonElement request)
    {
        if (NativeMessage is null) throw new InvalidOperationException("Extension background bridge is unavailable");
        using var resolve = JsonDocument.Parse(JsonSerializer.Serialize(new { operation = "resolveTarget", target = request.GetProperty("target") }));
        var frames = await NativeMessage(configuration.Entry, resolve.RootElement.Clone());
        foreach (var frame in frames.EnumerateArray())
        {
            var marker = frame.TryGetProperty("result", out var value) && value.ValueKind == JsonValueKind.String ? value.GetString() : null;
            var view = _views.FirstOrDefault(x => marker?.StartsWith(x.Marker + ":", StringComparison.Ordinal) == true);
            if (view is null) continue;
            var frameId = marker![(view.Marker.Length + 1)..];
            foreach (var context in view.Contexts.Where(x => x.Value.Frame == frameId &&
                         _worlds.TryGetValue(x.Value.World, out var world) && world.Configuration.Entry.Id == configuration.Entry.Id).ToArray())
            {
                var worldId = _worlds[context.Value.World].WorldId;
                if (configuration.State["worlds"]!.AsArray().FirstOrDefault(w => (w?["worldId"]?.GetValue<string>() ?? "") == worldId)?["messaging"]?.GetValue<bool>() != true) continue;
                using var result = JsonDocument.Parse(await EvaluateInContextAsync(view.Core, context.Key,
                    $"globalThis.__grancypherDispatchUserScriptMessage?.({request.GetProperty("message").GetRawText()},{request.GetProperty("sender").GetRawText()})").WaitAsync(TimeSpan.FromSeconds(30)));
                if (result.RootElement.GetProperty("result").TryGetProperty("value", out var response)) return JsonNode.Parse(response.GetRawText());
            }
        }
        return null;
    }

    private static async Task<string> EvaluateInContextAsync(CoreWebView2 core, int contextId, string expression)
    {
        var parameters = new JsonObject { ["expression"] = expression, ["returnByValue"] = true, ["awaitPromise"] = true };
        if (contextId != 0) parameters["contextId"] = contextId;
        return await core.CallDevToolsProtocolMethodAsync("Runtime.evaluate", parameters.ToJsonString());
    }
}
