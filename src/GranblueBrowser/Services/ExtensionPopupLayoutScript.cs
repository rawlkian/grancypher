namespace GranblueBrowser.Services;

internal static class ExtensionPopupLayoutScript
{
    public const string Source = """
        (() => {
          if (window.__grancypherPopupLayout) return;
          window.__grancypherPopupLayout = true;
          // Shrink-wrap default bodies, while letting extension-authored widths win.
          // Measuring a viewport-wide body feeds native resizing back into itself.
          const style = document.createElement('style');
          style.textContent = ':where(body){width:max-content;max-width:800px;height:max-content}';
          document.head.append(style);
          let timer, lastWidth = 0, lastHeight = 0, lastViewportWidth = 0, lastViewportHeight = 0;
          const report = () => {
            const body = document.body;
            if (!body) return;
            const bounds = body.getBoundingClientRect(), css = getComputedStyle(body);
            if (bounds.height <= 0) return; // Async extension menus initially have an empty body.
            const margin = name => {
              // Computed styles resolve auto margins into viewport-dependent
              // pixels. Counting them makes a centered menu grow on each report.
              const property = name.replace(/[A-Z]/g, c => '-'+c.toLowerCase());
              if (body.computedStyleMap?.().get(property)?.toString() === 'auto') return 0;
              return parseFloat(css[name]) || 0;
            };
            // In quirks mode body.scrollHeight is at least the viewport height,
            // even when its actual box is shorter. It cannot shrink a popup.
            let width = bounds.width;
            let height = bounds.height;
            // scrollHeight of nested scroll boxes is not the popup's visible
            // height. Their authored clipping must remain inside the viewport.
            width = Math.ceil(width + margin('marginLeft') + margin('marginRight'));
            height = Math.ceil(height + margin('marginTop') + margin('marginBottom'));
            if (width === lastWidth && height === lastHeight && innerWidth === lastViewportWidth && innerHeight === lastViewportHeight) return;
            lastWidth = width; lastHeight = height;
            lastViewportWidth = innerWidth; lastViewportHeight = innerHeight;
            chrome.webview.postMessage({type:'grancypher:popup-size', width, height, viewportWidth:innerWidth, viewportHeight:innerHeight});
          };
          const schedule = () => {
            if (timer) return;
            timer = setTimeout(() => { timer = 0; report(); }, 100);
          };
          window.__grancypherPopupLayoutReport = () => { lastWidth = 0; report(); };
          new ResizeObserver(schedule).observe(document.body);
          new MutationObserver(schedule).observe(document.documentElement,
            {subtree:true, childList:true, attributes:true, characterData:true});
          document.addEventListener('load', schedule, true);
          window.addEventListener('resize', schedule);
          document.fonts?.ready.then(schedule);
          schedule();
          document.addEventListener('keydown', event => {
            if (event.key === 'Escape') chrome.webview.postMessage({type:'grancypher:popup-close'});
          });
        })();
        """;
}
