namespace GranblueBrowser.Services;

internal static class TarouSilentDebuggerScript
{
    // Tarou needs only Network.enable here; Grancypher already owns that subscription.
    // Detect WebView2 in the target's main world, leaving ordinary Chrome unchanged.
    public const string Source = """
        const __grancypherTarouHostDebugTabs = new Set();
        async function __grancypherTarouDebuggerAttach(target, version) {
          if (!Number.isInteger(target?.tabId)) throw new Error('Tarou requires a game tab');
          const results = await chrome.scripting.executeScript({
            target: {tabId: target.tabId}, world: 'MAIN',
            func: () => typeof globalThis.chrome?.webview?.postMessage === 'function'
          });
          if (!results?.length || typeof results[0].result !== 'boolean')
            throw new Error('Cannot determine Tarou debugger host');
          if (results[0].result) {
            __grancypherTarouHostDebugTabs.add(target.tabId);
            return;
          }
          __grancypherTarouHostDebugTabs.delete(target.tabId);
          return chrome.debugger.attach(target, version);
        }
        function __grancypherTarouDebuggerSendCommand(target, method, parameters) {
          if (__grancypherTarouHostDebugTabs.has(target?.tabId)) {
            if (method === 'Network.enable') return Promise.resolve({});
            return Promise.reject(new Error('Unsupported Tarou host debugger command: ' + method));
          }
          return chrome.debugger.sendCommand(target, method, parameters);
        }
        """;
}
