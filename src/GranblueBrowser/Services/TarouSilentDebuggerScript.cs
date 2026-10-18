namespace GranblueBrowser.Services;

internal static class TarouSilentDebuggerScript
{
    // Tarou needs only Network.enable here; Grancypher already owns that subscription.
    // Detect WebView2 in the target's main world, leaving ordinary Chrome unchanged.
    public const string Source = """
        async function __grancypherTarouIsHostDebugTarget(target) {
          if (!Number.isInteger(target?.tabId)) throw new Error('Tarou requires a game tab');
          const results = await chrome.scripting.executeScript({
            target: {tabId: target.tabId}, world: 'MAIN',
            func: () => typeof globalThis.chrome?.webview?.postMessage === 'function'
          });
          if (!results?.length || typeof results[0].result !== 'boolean')
            throw new Error('Cannot determine Tarou debugger host');
          return results[0].result;
        }
        async function __grancypherTarouDebuggerAttach(target, version) {
          if (await __grancypherTarouIsHostDebugTarget(target)) return;
          return chrome.debugger.attach(target, version);
        }
        async function __grancypherTarouDebuggerSendCommand(target, method, parameters) {
          // 4.x can skip attach when the host's target is already attached.
          // Detect the host independently, including after worker restart.
          if (await __grancypherTarouIsHostDebugTarget(target)) {
            if (method === 'Network.enable') return Promise.resolve({});
            return Promise.reject(new Error('Unsupported Tarou host debugger command: ' + method));
          }
          return chrome.debugger.sendCommand(target, method, parameters);
        }
        """;
}
