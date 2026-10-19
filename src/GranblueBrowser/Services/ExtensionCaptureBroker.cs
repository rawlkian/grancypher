using System.Text.Json;
using GranblueBrowser.Models;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

// The allowlisted extension is host-owned. Third-party extensions keep their
// original permissions and receive captures only after a real toolbar action.
internal sealed class ExtensionCaptureBroker
{
    internal static string ExtensionId => HostCaptureIdentity.ExtensionId;
    private sealed record Reservation(BrowserExtensionEntry Entry, string Token, int TabId, DateTime Expires, bool Consumed = false);
    private sealed record CaptureGrant(BrowserExtensionEntry Entry, string Token, int TabId, string Origin);
    private readonly Dictionary<string, Reservation> _reservations = [];
    private readonly Dictionary<(string EntryId, int TabId), CaptureGrant> _grants = [];
    private readonly CoreWebView2 _helper;
    private readonly Dictionary<CoreWebView2, int> _tabIds = [];

    internal event Action<BrowserExtensionEntry, JsonElement>? StatusChanged;
    internal ExtensionCaptureBroker(CoreWebView2 helper)
    {
        _helper = helper;
        helper.WebMessageReceived += (_, args) =>
        {
            if (args.Source != $"chrome-extension://{ExtensionId}/controller.html") return;
            try
            {
                using var message = JsonDocument.Parse(args.WebMessageAsJson);
                var info = message.RootElement;
                if (!info.TryGetProperty("tabId", out var tab)) return;
                foreach (var reservation in _reservations.Values.Where(x => x.TabId == tab.GetInt32()).ToArray())
                    if (ExtensionService.IsEffective(reservation.Entry) && reservation.Token == reservation.Entry.ActionToken)
                        StatusChanged?.Invoke(reservation.Entry, info.Clone());
            }
            catch (JsonException) { }
        };
    }
    internal void Grant(BrowserExtensionEntry entry, int tabId) => _grants[(entry.Id, tabId)] = new(entry, entry.ActionToken, tabId,
        Origin(_tabIds.FirstOrDefault(pair => pair.Value == tabId).Key?.Source ?? ""));

    internal static string Prepare(string directory)
    {
        var folder = Path.Combine(directory, "HostTabCapture");
        Directory.CreateDirectory(folder);
        File.WriteAllText(Path.Combine(folder, "manifest.json"), JsonSerializer.Serialize(new
        { manifest_version = 3, name = "Grancypher host tab capture", version = "1.0", key = HostCaptureIdentity.PublicKey, permissions = new[] { "tabCapture", "debugger" } }));
        File.WriteAllText(Path.Combine(folder, "controller.html"), "<!doctype html><html><head><script src=\"capture.js\"></script></head><body></body></html>");
        File.WriteAllText(Path.Combine(folder, "capture.js"), HelperScript);
        return folder;
    }

    internal async Task<int?> GetTabIdAsync(CoreWebView2 core)
    {
        if (_tabIds.TryGetValue(core, out var known)) return known;
        using var info = JsonDocument.Parse(await core.CallDevToolsProtocolMethodAsync("Target.getTargetInfo", "{}"));
        var target = info.RootElement.GetProperty("targetInfo").GetProperty("targetId").GetString();
        var id = await EvaluateAsync($"globalThis.captureTabId({JsonSerializer.Serialize(target)})");
        if (id.ValueKind != JsonValueKind.Number) return null;
        var tabId = _tabIds[core] = id.GetInt32();
        core.NavigationStarting += (_, args) =>
        {
            foreach (var (key, grant) in _grants.ToArray())
                if (grant.TabId == tabId && grant.Origin != Origin(args.Uri)) _grants.Remove(key);
        };
        return tabId;
    }

    internal async Task<double> SetNativeZoomAsync(CoreWebView2 core, double factor)
    {
        if (!double.IsFinite(factor) || factor is < .5 or > 2.5) throw new ArgumentOutOfRangeException(nameof(factor));
        var tabId = await GetTabIdAsync(core) ?? throw new InvalidOperationException("Native zoom tab is not ready.");
        // manual mode only reports zoom changes; automatic mode actually scales
        // layout/input. per-tab keeps same-origin primary/secondary panes independent.
        var result = await EvaluateAsync($"(async()=>{{await chrome.tabs.setZoomSettings({tabId},{{mode:'automatic',scope:'per-tab'}});await chrome.tabs.setZoom({tabId},{JsonSerializer.Serialize(factor)});return await chrome.tabs.getZoom({tabId});}})()");
        var applied = result.GetDouble();
        if (Math.Abs(applied - factor) > .001) throw new InvalidOperationException("Browser rejected the requested native zoom.");
        return applied;
    }

    internal async Task<object?> ExecuteAsync(BrowserExtensionEntry entry, JsonElement request)
    {
        if (!ExtensionService.IsEffective(entry) || !HasPermission(entry)) throw new InvalidOperationException("The tabCapture permission is not granted.");
        foreach (var key in _reservations.Where(x => x.Value.Expires < DateTime.UtcNow).Select(x => x.Key).ToArray()) _reservations.Remove(key);
        var method = request.GetProperty("method").GetString();
        if (method == "capturedTabs")
        {
            var captures = await EvaluateAsync("globalThis.captureStates()");
            return captures.EnumerateArray().Where(capture => _reservations.TryGetValue(capture.GetProperty("id").GetString()!, out var reservation) &&
                reservation.Entry.Id == entry.Id && reservation.Token == entry.ActionToken)
                .Select(capture => new { tabId = capture.GetProperty("tabId").GetInt32(), status = capture.GetProperty("status").GetString(), fullscreen = false }).ToArray();
        }
        if (method == "reserve")
        {
            var tabId = request.GetProperty("tabId").GetInt32();
            if (!IsGranted(entry, tabId)) throw new InvalidOperationException("Invoke the extension on this page before capturing it.");
            if (request.TryGetProperty("consumerTabId", out var consumer) && consumer.ValueKind != JsonValueKind.Null)
                throw new InvalidOperationException("consumerTabId capture is not supported by this WebView2 bridge.");
            var id = "grancypher-tab-capture:" + Guid.NewGuid().ToString("N");
            _reservations[id] = new(entry, entry.ActionToken, tabId, DateTime.UtcNow.AddSeconds(10));
            return id;
        }
        var streamId = request.GetProperty("streamId").GetString()!;
        if (!_reservations.TryGetValue(streamId, out var reservation) || reservation.Entry.Id != entry.Id || reservation.Token != entry.ActionToken)
            throw new InvalidOperationException("Invalid or expired capture stream id.");
        if (method == "offer")
        {
            if (reservation.Consumed) throw new InvalidOperationException("Capture stream id has already been consumed.");
            if (!IsGranted(entry, reservation.TabId)) throw new InvalidOperationException("Capture permission was revoked.");
            if (request.TryGetProperty("video", out var video) && video.ValueKind != JsonValueKind.False)
                throw new InvalidOperationException("This bridge currently supports audio-only tab capture.");
            _reservations[streamId] = reservation with { Expires = DateTime.MaxValue, Consumed = true };
            try { return await EvaluateAsync($"globalThis.captureOffer({JsonSerializer.Serialize(streamId)},{reservation.TabId})"); }
            catch { _reservations.Remove(streamId); throw; }
        }
        if (method == "answer") return await EvaluateAsync($"globalThis.captureAnswer({JsonSerializer.Serialize(streamId)},{JsonSerializer.Serialize(request.GetProperty("answer"))})");
        if (method == "stop")
        {
            _reservations.Remove(streamId);
            var result = await EvaluateAsync($"globalThis.captureStop({JsonSerializer.Serialize(streamId)})");
            StatusChanged?.Invoke(entry, JsonSerializer.SerializeToElement(new { tabId = reservation.TabId, status = "stopped", fullscreen = false }));
            return result;
        }
        throw new ArgumentException("Unsupported capture operation.");
    }

    internal async Task StopDisabledAsync()
    {
        foreach (var (id, grant) in _grants.ToArray())
            if (!ExtensionService.IsEffective(grant.Entry) || !HasPermission(grant.Entry) || grant.Token != grant.Entry.ActionToken) _grants.Remove(id);
        foreach (var (id, reservation) in _reservations.ToArray())
            if (!ExtensionService.IsEffective(reservation.Entry) || !HasPermission(reservation.Entry) || reservation.Token != reservation.Entry.ActionToken)
            {
                _reservations.Remove(id); _grants.Remove((reservation.Entry.Id, reservation.TabId));
                try { await EvaluateAsync($"globalThis.captureStop({JsonSerializer.Serialize(id)})"); }
                catch (Exception ex) { AppServices.Log("Capture cleanup: " + ex.Message); }
            }
    }

    private bool IsGranted(BrowserExtensionEntry entry, int tabId) => _grants.TryGetValue((entry.Id, tabId), out var grant) &&
        grant.Token == entry.ActionToken && grant.TabId == tabId;

    private static string Origin(string source) => Uri.TryCreate(source, UriKind.Absolute, out var uri)
        ? uri.GetComponents(UriComponents.SchemeAndServer, UriFormat.UriEscaped) : source;

    private static bool HasPermission(BrowserExtensionEntry entry) => entry.Permissions.Contains("tabCapture") ||
        entry.OptionalPermissions.Contains("tabCapture") && entry.GrantedOptionalPermissions.Contains("tabCapture");

    private async Task<JsonElement> EvaluateAsync(string expression)
    {
        var key = "capture" + Guid.NewGuid().ToString("N");
        await _helper.ExecuteScriptAsync($"(async()=>{{try{{globalThis['{key}']=JSON.stringify({{value:await ({expression})}});}}catch(error){{globalThis['{key}']=JSON.stringify({{error:error.message}});}}}})()");
        for (var attempt = 0; attempt < 200; attempt++)
        {
            var value = await _helper.ExecuteScriptAsync($"globalThis['{key}']??null");
            if (value != "null")
            {
                await _helper.ExecuteScriptAsync($"delete globalThis['{key}']");
                using var parsed = JsonDocument.Parse(JsonSerializer.Deserialize<string>(value)!);
                if (parsed.RootElement.TryGetProperty("error", out var error)) throw new InvalidOperationException(error.GetString());
                return parsed.RootElement.TryGetProperty("value", out var result) ? result.Clone() : JsonSerializer.SerializeToElement((object?)null);
            }
            await Task.Delay(50);
        }
        throw new TimeoutException("Capture helper did not respond.");
    }

    private const string HelperScript = """
        const captures=new Map();
        chrome.tabCapture.onStatusChanged.addListener(info=>chrome.webview.postMessage(info));
        globalThis.captureTabId=async id=>(await chrome.debugger.getTargets()).find(target=>target.id===id)?.tabId??null;
        globalThis.captureStates=()=>Array.from(captures,([id,capture])=>({id,tabId:capture.tabId,status:capture.pc.connectionState==='connected'?'active':'pending'}));
        const iceReady=pc=>pc.iceGatheringState==='complete'?Promise.resolve():new Promise(resolve=>{
          const done=()=>{if(pc.iceGatheringState==='complete'){pc.removeEventListener('icegatheringstatechange',done);resolve();}};
          pc.addEventListener('icegatheringstatechange',done);setTimeout(resolve,2000);
        });
        globalThis.captureStop=id=>{const capture=captures.get(id);if(!capture)return;captures.delete(id);capture.pc.close();for(const track of [...capture.stream.getTracks(),...capture.relay.getTracks()])track.stop();capture.context.close().catch(()=>{});};
        globalThis.captureOffer=async(id,tabId)=>{
          if(captures.has(id))throw new Error('Capture stream id has already been consumed.');
          const nativeId=await chrome.tabCapture.getMediaStreamId({targetTabId:tabId});
          const stream=await navigator.mediaDevices.getUserMedia({audio:{mandatory:{chromeMediaSource:'tab',chromeMediaSourceId:nativeId}},video:false});
          let context,pc;
          try{
          context=new AudioContext();const source=context.createMediaStreamSource(stream),output=context.createMediaStreamDestination(),silent=context.createGain();
          silent.gain.value=0;source.connect(output);source.connect(silent).connect(context.destination);await context.resume();
          const relay=output.stream;pc=new RTCPeerConnection({iceServers:[]});captures.set(id,{stream,relay,pc,context,source,output,silent,tabId});
          pc.addEventListener('connectionstatechange',()=>{if(['failed','closed'].includes(pc.connectionState))captureStop(id);});
          for(const track of relay.getTracks())pc.addTrack(track,relay);
          for(const track of stream.getTracks())track.addEventListener('ended',()=>captureStop(id));
          await pc.setLocalDescription(await pc.createOffer());await iceReady(pc);return pc.localDescription.toJSON();}
          catch(error){captureStop(id);pc?.close();for(const track of stream.getTracks())track.stop();if(context&&context.state!=='closed')context.close().catch(()=>{});throw error;}
        };
        globalThis.captureAnswer=async(id,answer)=>{const capture=captures.get(id);if(!capture)throw new Error('Capture ended.');await capture.pc.setRemoteDescription(answer);return true;};
        """;
}
