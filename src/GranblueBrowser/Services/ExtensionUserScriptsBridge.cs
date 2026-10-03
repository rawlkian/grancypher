using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text.Json;
using GranblueBrowser.Models;

namespace GranblueBrowser.Services;

// Per-extension authenticated transport for the host-managed user script API.
internal sealed class ExtensionUserScriptsBridge : IDisposable
{
    private readonly HttpListener _listener = new();
    private readonly Dictionary<string, BrowserExtensionEntry> _clients = [];
    private readonly object _gate = new();
    public string Origin { get; }
    public ExtensionUserScriptRuntime Runtime { get; } = new();

    public ExtensionUserScriptsBridge()
    {
        var socket = new TcpListener(IPAddress.Loopback, 0);
        socket.Start();
        var port = ((IPEndPoint)socket.LocalEndpoint).Port;
        socket.Stop();
        Origin = $"http://127.0.0.1:{port}";
        _listener.Prefixes.Add(Origin + "/");
        _listener.Start();
        _ = ListenAsync();
    }

    public string Register(BrowserExtensionEntry entry)
    {
        var token = Convert.ToHexString(RandomNumberGenerator.GetBytes(32));
        lock (_gate)
        {
            foreach (var previous in _clients.Where(x => x.Value.Id == entry.Id).Select(x => x.Key).ToArray())
                _clients.Remove(previous);
            _clients[token] = entry;
        }
        return Origin + "/" + token;
    }

    private async Task ListenAsync()
    {
        while (_listener.IsListening)
        {
            try { var context = await _listener.GetContextAsync(); _ = HandleAsync(context); }
            catch (Exception ex) when (ex is HttpListenerException or ObjectDisposedException) { break; }
        }
    }

    private async Task HandleAsync(HttpListenerContext context)
    {
        try
        {
            var request = context.Request;
            var token = request.Url?.AbsolutePath.Trim('/') ?? string.Empty;
            BrowserExtensionEntry? client;
            lock (_gate)
                _clients.TryGetValue(token, out client);
            if (client is null) { await WriteErrorAsync(context, 403, "Extension authorization is invalid"); return; }
            var origin = request.Headers["Origin"];
            if (!string.IsNullOrEmpty(origin) && origin != $"chrome-extension://{client.ExtensionId}")
            { await WriteErrorAsync(context, 403, "Extension origin is invalid"); return; }
            context.Response.Headers["Access-Control-Allow-Origin"] = $"chrome-extension://{client.ExtensionId}";
            if (!client.Enabled || !client.AllowUserScripts ||
                !AppServices.Settings.Current.ChromeExtensionsEnabled)
            { await WriteErrorAsync(context, 403, "User script permission is disabled"); return; }
            context.Response.Headers["Access-Control-Allow-Headers"] = "Content-Type";
            if (request.HttpMethod == "OPTIONS") { context.Response.StatusCode = 204; return; }
            if (request.HttpMethod != "POST") { await WriteErrorAsync(context, 405, "POST is required"); return; }
            const int limit = 16 * 1024 * 1024;
            if (request.ContentLength64 < 0 || request.ContentLength64 > limit)
            { await WriteErrorAsync(context, 413, "User script request exceeds the size limit"); return; }
            using var memory = new MemoryStream();
            var buffer = new byte[8192];
            while (true)
            {
                var count = await request.InputStream.ReadAsync(buffer);
                if (count == 0) break;
                if (memory.Length + count > limit) { await WriteErrorAsync(context, 413, "User script request exceeds the size limit"); return; }
                memory.Write(buffer, 0, count);
            }
            using var document = JsonDocument.Parse(memory.ToArray());
            var result = await Runtime.ExecuteAsync(client, document.RootElement);
            var body = JsonSerializer.SerializeToUtf8Bytes(new { value = result });
            context.Response.ContentType = "application/json";
            context.Response.ContentLength64 = body.Length;
            await context.Response.OutputStream.WriteAsync(body);
        }
        catch (Exception ex)
        {
            await WriteErrorAsync(context, 500, ex.Message);
            AppServices.Log($"Extension script registration failed: {ex.Message}");
        }
        finally { context.Response.Close(); }
    }

    private static async Task WriteErrorAsync(HttpListenerContext context, int status, string message)
    {
        context.Response.StatusCode = status;
        var error = JsonSerializer.SerializeToUtf8Bytes(new { error = message });
        context.Response.ContentType = "application/json";
        context.Response.ContentLength64 = error.Length;
        await context.Response.OutputStream.WriteAsync(error);
    }

    public void Dispose() => _listener.Close();

    internal static string BuildScript(string endpoint) => "const __grancypherEndpoint = " + JsonSerializer.Serialize(endpoint) + ";\n" + CompatibilityScript;

    internal const string CompatibilityScript = """
        (() => {
          if (chrome.userScripts || !chrome.scripting || !chrome.storage) return;
          const packet = '__grancypher_user_script_message_v1';
          const event = () => {
            const listeners = new Set();
            return {addListener:f=>listeners.add(f), removeListener:f=>listeners.delete(f),
              hasListener:f=>listeners.has(f), hasListeners:()=>!!listeners.size,
              emit:(...args)=>{let result; for(const f of listeners) if(f(...args)===true) result=true; return result;}};
          };
          const messages = event(), connections = event();
          // Native runtime messaging is scoped to this extension ID.
          chrome.runtime.onMessage.addListener((message,sender,reply) => {
            if(sender.id !== chrome.runtime.id || message?.type !== packet) return;
            return messages.emit(message.data, {...sender, ...message.sourceSender, tab:message.sourceTab || sender.tab, url:message.sourceUrl || sender.url, userScriptWorldId:message.worldId || ''}, reply);
          });
          chrome.runtime.onConnect.addListener(port => {
            if(port.sender?.id !== chrome.runtime.id || !port.name.startsWith(packet+':')) return;
            const [encoded,...name] = port.name.slice(packet.length+1).split(':');
            let context;try{context=JSON.parse(decodeURIComponent(encoded));}catch{context={worldId:encoded};}
            connections.emit({...port, name:name.join(':'), sender:{...port.sender,...context.sender,tab:context.tab || port.sender.tab,userScriptWorldId:context.worldId},
              onMessage:port.onMessage,onDisconnect:port.onDisconnect,
              postMessage:port.postMessage.bind(port),disconnect:port.disconnect.bind(port)});
          });
          Object.defineProperty(chrome.runtime,'onUserScriptMessage',{value:messages, configurable:true});
          Object.defineProperty(chrome.runtime,'onUserScriptConnect',{value:connections, configurable:true});
          let queue = Promise.resolve();
          const serial = f => {const task=queue.then(f);queue=task.catch(()=>{});return task;};
          const request=async body=>{
            const response=await fetch(__grancypherEndpoint,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
            const result=await response.json();
            if(!response.ok || result.error)throw Error(result.error||'Grancypher user script bridge is unavailable');
            return result.value;
          };
          const expand=async script=>{
            const copy=JSON.parse(JSON.stringify(script));
            if(!copy.js)return copy;
            copy.js=await Promise.all(copy.js.map(async source=>{
              if(typeof source.code==='string' && source.file===undefined)return {code:source.code};
              if(typeof source.file!=='string' || source.code!==undefined)throw Error('Each source requires code or file');
              const root=new URL(chrome.runtime.getURL('/')),url=new URL(source.file,root);
              if(url.protocol!==root.protocol || url.host!==root.host)throw Error('Script file must belong to this extension');
              const response=await fetch(url);if(!response.ok)throw Error('Script file not found');
              return {code:await response.text(),originalFile:source.file};
            }));
            return copy;
          };
          const api={
            register:scripts=>serial(async()=>{await request({operation:'register',scripts:await Promise.all(scripts.map(expand))});}),
            update:scripts=>serial(async()=>{await request({operation:'update',scripts:await Promise.all(scripts.map(expand))});}),
            getScripts:filter=>serial(async()=>{
              const scripts=await request({operation:'getScripts',filter});
              return scripts.map(s=>({...s,js:s.js.map(source=>source.originalFile?{file:source.originalFile}:{code:source.code})}));
            }),
            unregister:filter=>serial(async()=>{await request({operation:'unregister',filter});}),
            configureWorld:properties=>serial(async()=>{await request({operation:'configureWorld',properties});}),
            getWorldConfigurations:()=>serial(()=>request({operation:'getWorldConfigurations'})),
            resetWorldConfiguration:worldId=>serial(async()=>{await request({operation:'resetWorldConfiguration',properties:{worldId:worldId||''}});}),
            execute:injection=>serial(async()=>request({operation:'execute',injection:await expand(injection)}))
          };
          if(chrome.tabs?.sendMessage){
            const native=chrome.tabs.sendMessage.bind(chrome.tabs);
            chrome.tabs.sendMessage=(tabId,message,...args)=>{
              const callback=typeof args.at(-1)==='function'?args.pop():null,options=args[0]||{};
              const task=(async()=>{
                try{return await native(tabId,message,options);}catch(error){
                  const target={tabId,...(options.frameId!==undefined?{frameIds:[options.frameId]}:{allFrames:true}),...(options.documentId?{documentIds:[options.documentId]}:{})};
                  return request({operation:'sendToScripts',target,message,sender:{id:chrome.runtime.id,url:typeof location==='undefined'?'':location.href}});
                }
              })();
              if(!callback)return task;task.then(callback,()=>callback());
            };
          }
          Object.defineProperty(chrome,'userScripts',{value:api, configurable:true});
          Object.defineProperty(chrome.userScripts,'__grancypherCompatibility',{value:true});
        })();
        """;
}
