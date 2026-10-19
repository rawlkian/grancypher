using System.Globalization;

namespace GranblueBrowser.Services;

internal static class BrowserZoomScript
{
    public static string Create(double factor, bool native = false) => (native ? NativeWheelScript : Script).Replace("__SAVED_ZOOM__",
        (double.IsFinite(factor) ? Math.Clamp(factor, .5, 2.5) : 1).ToString(CultureInfo.InvariantCulture), StringComparison.Ordinal);

    // Only sends wheel intent to the host; rendering and coordinates are scaled
    // by Chromium's automatic per-tab zoom, never by document CSS.
    private const string NativeWheelScript = """
        (() => {
          const state = window.__grancypherNativeZoom ??= { factor: __SAVED_ZOOM__ };
          state.abort?.abort();
          state.abort = new AbortController();
          window.addEventListener('wheel', event => {
            if (!event.ctrlKey || event.deltaY === 0) return;
            event.preventDefault();
            event.stopImmediatePropagation();
            const next = Math.max(.5, Math.min(2.5,
              Math.round((state.factor + (event.deltaY < 0 ? .1 : -.1)) * 10) / 10));
            if (next === state.factor) return;
            state.factor = next;
            window.chrome?.webview?.postMessage(`grancypher:zoom:${next}`);
          }, { capture: true, passive: false, signal: state.abort.signal });
          return true;
        })();
        """;

    private const string Script = """
        (() => {
          const state = window.__grancypherZoom ??= { factor: __SAVED_ZOOM__ };
          state.abort?.abort();
          state.observer?.disconnect();
          state.abort = new AbortController();
          const signal = state.abort.signal;
          const apply = () => {
            document.documentElement?.style.setProperty('zoom', `${state.factor * 100}%`, 'important');
          };
          state.apply = apply;
          apply();
          if (!document.documentElement) {
            state.observer = new MutationObserver(() => {
              if (!document.documentElement) return;
              state.observer.disconnect();
              apply();
            });
            state.observer.observe(document, { childList: true });
          }
          document.addEventListener('DOMContentLoaded', apply, { once: true, signal });
          window.addEventListener('wheel', event => {
            if (!event.ctrlKey || event.deltaY === 0) return;
            event.preventDefault();
            event.stopImmediatePropagation();
            const next = Math.max(.5, Math.min(2.5,
              Math.round((state.factor + (event.deltaY < 0 ? .1 : -.1)) * 10) / 10));
            if (next === state.factor) return;
            state.factor = next;
            apply();
            window.chrome?.webview?.postMessage(`grancypher:zoom:${next}`);
          }, { capture: true, passive: false, signal });
          return true;
        })();
        """;
}
