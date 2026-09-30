using System.Globalization;
using System.Text.Json;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

public static class PageCustomizationService
{
    public static async Task DisableNativePageGesturesAsync(CoreWebView2 webView) =>
        await webView.AddScriptToExecuteOnDocumentCreatedAsync("""
            window.addEventListener('contextmenu', event => event.preventDefault(), true);
            window.addEventListener('dragstart', event => event.preventDefault(), true);
            """);

    private const string GameViewportScript = """
        (() => {
            if (location.hostname !== 'game.granbluefantasy.jp') return;
            if (window.__grancypherFitGame) {
                window.__grancypherFitGame();
                return;
            }

            // Match the document-start layout rules used by GranBlue POPUP,
            // with a structural fallback for newer Mobage class names.
            const style = document.createElement('style');
            style.textContent = `
                ._2BWqQOPyLjOBWS8uhzI9ht:nth-of-type(1),
                ._3CTtyx1weTpsYWGGPfcPYc:nth-of-type(1),
                ._gpf-navL:nth-of-type(1),
                *:has(+ * > #mobage-game-container) {
                    display: none !important;
                }
                #gree-game-container, .slide-menu,
                .SdEyhW_kE0xoDznTZ5Wr-:nth-of-type(2) {
                    margin-left: 0 !important;
                }
            `;
            const installStyle = () => {
                if (!document.documentElement) return false;
                document.documentElement.appendChild(style);
                return true;
            };
            if (!installStyle()) {
                const styleObserver = new MutationObserver(() => {
                    if (installStyle()) styleObserver.disconnect();
                });
                styleObserver.observe(document, { childList: true });
            }

            let reportedWidth = 0;
            const apply = (notify = true) => {
                const game = document.getElementById('mobage-game-container');
                const panel = game?.parentElement;
                const menu = panel?.previousElementSibling;
                if (!game || !panel) return false;

                const gameRect = game.getBoundingClientRect();
                let cropped = gameRect.left <= 2;
                if (menu && menu.parentElement === panel.parentElement) {
                    const menuRect = menu.getBoundingClientRect();
                    if (menuRect.width >= 40 && menuRect.width <= 100 &&
                        gameRect.left >= menuRect.right - 2) {
                        menu.style.setProperty('display', 'none', 'important');
                    }
                    cropped = getComputedStyle(menu).display === 'none';
                }

                const width = gameWidth();
                if (cropped && notify && width >= 300 && width <= 1200 &&
                    Math.abs(width - reportedWidth) > 1) {
                    reportedWidth = width;
                    window.chrome?.webview?.postMessage(
                        'grancypher:game-width:' + width.toFixed(2) + ':' + window.innerWidth.toFixed(2));
                }
                return cropped && width >= 300 && game.getBoundingClientRect().left <= 2;
            };

            window.__grancypherFitGame = () => {
                if (!apply(false)) return null;
                return gameWidth();
            };

            // The game changes CSS zoom for its Size setting. GranBlue POPUP
            // reads the same zoom on resize; observe the zoom style as well so
            // this still works when WebView2 does not emit a window resize.
            const zoomSelector = '#mobage-game-container[style*="zoom"], ' +
                '#gree-game-container[style*="zoom"], .slide-menu[style*="zoom"]';
            const zoomHostSelector = '#mobage-game-container, #gree-game-container, .slide-menu';
            let zoomElements = [];
            let lastZoom = null;
            const readZoom = () => {
                const element = document.querySelector(zoomSelector);
                const value = element ? parseFloat(getComputedStyle(element).zoom) : 1.5;
                return Number.isFinite(value) && value > 0 ? value : null;
            };
            const onZoomChanged = () => {
                if (!zoomElements.length) return;
                const zoom = readZoom();
                if (zoom == null) return;
                if (lastZoom == null) { lastZoom = zoom; return; }
                if (Math.abs(zoom - lastZoom) < 0.02) return;
                lastZoom = zoom;
                window.chrome?.webview?.postMessage('grancypher:game-size-changed');
            };
            const zoomObserver = new MutationObserver(onZoomChanged);
            const watchZoomElement = () => {
                const elements = [...document.querySelectorAll(zoomHostSelector)];
                if (elements.length === zoomElements.length &&
                    elements.every((element, index) => element === zoomElements[index])) return;
                zoomObserver.disconnect();
                zoomElements = elements;
                lastZoom = elements.length ? readZoom() : null;
                for (const element of elements) zoomObserver.observe(element,
                    { attributes: true, attributeFilter: ['style', 'class'] });
            };
            window.addEventListener('resize', onZoomChanged);

            function gameWidth() {
                const game = document.getElementById('mobage-game-container');
                const wrapper = game?.querySelector('#wrapper');
                if (!game || !wrapper) return null;
                // Measure the actual game content. Host window chrome is accounted for
                // separately, so only one CSS pixel is needed for fractional rounding.
                const gameRect = game.getBoundingClientRect();
                const wrapperRect = wrapper.getBoundingClientRect();
                return Math.ceil(wrapperRect.right - gameRect.left + 1);
            }

            const observer = new MutationObserver(() => {
                if (apply()) observer.disconnect();
            });
            observer.observe(document, { childList: true, subtree: true });
            document.addEventListener('DOMContentLoaded', apply, { once: true });
            window.addEventListener('load', apply, { once: true });
            setInterval(() => { apply(); watchZoomElement(); }, 500);
            document.addEventListener('DOMContentLoaded', watchZoomElement, { once: true });
            apply();
            watchZoomElement();
        })();
        """;

    public static async Task<GameViewportSize?> ReapplyAsync(CoreWebView2 webView)
    {
        var result = await webView.ExecuteScriptAsync("""
            (() => {
                const content = window.__grancypherFitGame?.();
                return content == null ? null : { content, viewport: window.innerWidth };
            })()
            """);
        using var document = JsonDocument.Parse(result);
        if (document.RootElement.ValueKind != JsonValueKind.Object) return null;
        var content = document.RootElement.GetProperty("content").GetDouble();
        var viewport = document.RootElement.GetProperty("viewport").GetDouble();
        return content is >= 300 and <= 1200 && viewport > 0
            ? new GameViewportSize(content, viewport) : null;
    }

    public static async Task RegisterAsync(CoreWebView2 webView)
    {
        await webView.AddScriptToExecuteOnDocumentCreatedAsync(GameViewportScript);
    }
}

public readonly record struct GameViewportSize(double ContentWidth, double ViewportWidth);
