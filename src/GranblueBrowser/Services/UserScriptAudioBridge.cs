using System.Runtime.CompilerServices;
using System.Security.Cryptography;
using System.Text.Json;
using GranblueBrowser.Models;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

internal sealed class UserScriptAudioBridge
{
    private static readonly ConditionalWeakTable<CoreWebView2, UserScriptAudioBridge> Bridges = new();
    private readonly CoreWebView2 _core;
    private readonly Dictionary<string, UserScriptEntry> _scripts = [];
    private readonly Dictionary<string, HashSet<Action<string>>> _listeners = [];
    private bool _lastMuted, _lastAudible;

    private UserScriptAudioBridge(CoreWebView2 core)
    {
        _core = core;
        _lastMuted = core.IsMuted;
        _lastAudible = core.IsDocumentPlayingAudio;
        core.WebMessageReceived += (_, args) => Receive(args, core.PostWebMessageAsJson);
        core.IsMutedChanged += (_, _) => Changed();
        core.IsDocumentPlayingAudioChanged += (_, _) => Changed();
        core.NavigationStarting += (_, _) => _listeners.Clear();
        core.FrameCreated += (_, args) => Attach(args.Frame);
    }

    private void Attach(CoreWebView2Frame frame)
    {
        Action<string> send = frame.PostWebMessageAsJson;
        frame.WebMessageReceived += (_, args) => Receive(args, send);
        frame.Destroyed += (_, _) => { foreach (var listeners in _listeners.Values) listeners.Remove(send); };
        frame.FrameCreated += (_, args) => Attach(args.Frame);
    }

    internal static UserScriptAudioBridge For(CoreWebView2 core) => Bridges.GetValue(core, key => new(key));
    internal void Clear() { _scripts.Clear(); _listeners.Clear(); }
    internal string Add(UserScriptEntry script)
    {
        if (!UserScriptService.MetadataAll(script.Source, "grant").Any(x => x is "GM_audio" or "GM.audio")) return "";
        var token = Convert.ToHexString(RandomNumberGenerator.GetBytes(24));
        _scripts[token] = script;
        return token;
    }

    private object State()
    {
        var state = new Dictionary<string, object> { ["isMuted"] = _core.IsMuted, ["isAudible"] = _core.IsDocumentPlayingAudio };
        if (_core.IsMuted) state["muteReason"] = "extension";
        return state;
    }
    private void Receive(CoreWebView2WebMessageReceivedEventArgs args, Action<string> send)
    {
        try
        {
            using var document = JsonDocument.Parse(args.WebMessageAsJson);
            var message = document.RootElement;
            if (message.ValueKind != JsonValueKind.Object || !message.TryGetProperty("type", out var type) || type.GetString() != "grancypher:userscript-audio") return;
            var token = message.GetProperty("token").GetString()!;
            if (!_scripts.TryGetValue(token, out var script) || !script.Enabled ||
                !UserScriptService.MetadataAll(script.Source, "grant").Any(x => x is "GM_audio" or "GM.audio")) return;
            var requestId = message.GetProperty("requestId").GetString();
            string? error = null;
            object? value = null;
            try
            {
                switch (message.GetProperty("method").GetString())
                {
                    case "setMute": _core.IsMuted = message.GetProperty("isMuted").GetBoolean(); break;
                    case "getState": value = State(); break;
                    case "listen":
                        if (!_listeners.TryGetValue(token, out var listeners)) _listeners[token] = listeners = [];
                        if (message.GetProperty("listening").GetBoolean()) listeners.Add(send); else listeners.Remove(send);
                        break;
                    default: throw new ArgumentException("Unsupported audio operation.");
                }
            }
            catch (Exception ex) { error = ex.Message; }
            send(JsonSerializer.Serialize(new { type = "grancypher:userscript-audio", token, requestId, value, error }));
        }
        catch (Exception ex) when (ex is JsonException or InvalidOperationException or KeyNotFoundException) { }
    }

    private void Changed()
    {
        var muted = _core.IsMuted; var audible = _core.IsDocumentPlayingAudio;
        var change = new Dictionary<string, object>();
        if (muted != _lastMuted) change["muted"] = muted ? "extension" : false;
        if (audible != _lastAudible) change["audible"] = audible;
        _lastMuted = muted; _lastAudible = audible;
        if (change.Count == 0) return;
        foreach (var (token, script) in _scripts)
            if (script.Enabled && _listeners.TryGetValue(token, out var listeners))
                foreach (var send in listeners.ToArray())
                    try { send(JsonSerializer.Serialize(new { type = "grancypher:userscript-audio", token, change })); }
                    catch (Exception ex) { AppServices.Log("Audio listener detached: " + ex.Message); listeners.Remove(send); }
    }

    internal static string Build(string token) => "const audioToken=" + JsonSerializer.Serialize(token) + ";\n" + """
        const audioPending=new Map(),audioListeners=new Set();
        window.chrome?.webview?.addEventListener('message',event=>{
          const message=event.data;
          if(message?.type!=='grancypher:userscript-audio'||message.token!==audioToken)return;
          if(message.change){for(const listener of audioListeners)try{listener(message.change);}catch(error){reportError(error,'audio');}return;}
          const pending=audioPending.get(message.requestId);
          if(pending){audioPending.delete(message.requestId);clearTimeout(pending.timer);message.error?pending.reject(new Error(message.error)):pending.resolve(message.value);}
        });
        const audioRequest=(method,details={})=>new Promise((resolve,reject)=>{
          const requestId=crypto.randomUUID();
          const timer=setTimeout(()=>{audioPending.delete(requestId);reject(new Error('Audio host did not respond.'));},10000);
          audioPending.set(requestId,{resolve,reject,timer});
          window.chrome.webview.postMessage({type:'grancypher:userscript-audio',token:audioToken,requestId,method,...details});
        });
        const audioResult=(task,callback,state=false)=>{
          const normalized=state?task:task.then(()=>undefined);
          if(typeof callback!=='function')return normalized;
          normalized.then(value=>state?callback(value):callback(),error=>state?callback(undefined):callback(error.message));
        };
        const GM_audio={
          setMute(details,callback){if(typeof details?.isMuted!=='boolean')throw new TypeError('isMuted must be a boolean');return audioResult(audioRequest('setMute',{isMuted:details.isMuted}),callback);},
          getState(callback){return audioResult(audioRequest('getState'),callback,true);},
          addStateChangeListener(listener,callback){if(typeof listener!=='function')throw new TypeError('Audio listener must be a function');audioListeners.add(listener);return audioResult(audioRequest('listen',{listening:true}),callback);},
          removeStateChangeListener(listener,callback){audioListeners.delete(listener);return audioResult(audioRequest('listen',{listening:audioListeners.size>0}),callback);}
        };
        """;
}
