using System.Globalization;
using System.Text.Json;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

public static class PageCustomizationService
{
    private const string IdentityResizeGuardScript = """
        (() => {
            if (window.__grancypherIdentityResizeGuard) return;
            const guard = { active: false, until: 0 };
            window.__grancypherIdentityResizeGuard = guard;
            window.addEventListener('resize', event => {
                if (guard.active || performance.now() < guard.until)
                    event.stopImmediatePropagation();
            }, true);
        })();
        """;

    public static async Task ProtectIdentityDialogResizeAsync(CoreWebView2 webView, bool visible)
    {
        // Arm the guard before changing native bounds. Restoring the old size can
        // also dispatch resize after the native dialogClosed event has returned.
        await webView.ExecuteScriptAsync(IdentityResizeGuardScript +
            $"\nwindow.__grancypherIdentityResizeGuard.active = {visible.ToString().ToLowerInvariant()};" +
            "window.__grancypherIdentityResizeGuard.until = performance.now() + 1200;");
    }

    public static async Task<string> RegisterInteractionSettingsAsync(CoreWebView2 webView,
        bool elementDraggingEnabled) =>
        await webView.AddScriptToExecuteOnDocumentCreatedAsync($$"""
            window.__grancypherElementDraggingEnabled = {{elementDraggingEnabled.ToString().ToLowerInvariant()}};
            if (!window.__grancypherDragGuardInstalled) {
                window.__grancypherDragGuardInstalled = true;
                window.addEventListener('dragstart', event => {
                    if (!window.__grancypherElementDraggingEnabled) event.preventDefault();
                }, true);
            }
            """);

    public static async Task ApplyInteractionSettingsAsync(CoreWebView2 webView,
        bool contextMenusEnabled, bool elementDraggingEnabled)
    {
        webView.Settings.AreDefaultContextMenusEnabled = contextMenusEnabled;
        await webView.ExecuteScriptAsync(
            $"window.__grancypherElementDraggingEnabled = {elementDraggingEnabled.ToString().ToLowerInvariant()};");
    }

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
                *:has(+ * > #gree-game-container) {
                    display: none !important;
                }
                /* Mobile pages can render the game directly without a platform container. */
                body:has(> #wrapper), body > #wrapper {
                    margin-left: 0 !important;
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
            const gameContainer = () => {
                const wrapper = document.getElementById('wrapper');
                return wrapper?.closest('#mobage-game-container, #gree-game-container') || wrapper;
            };
            const apply = (notify = true) => {
                const game = gameContainer();
                const panel = game?.parentElement;
                const menu = panel?.previousElementSibling;
                if (!game || !panel) return false;

                const gameRect = game.getBoundingClientRect();
                let cropped = gameRect.left <= 2;
                if (game.id !== 'wrapper' && menu && menu.parentElement === panel.parentElement) {
                    const menuRect = menu.getBoundingClientRect();
                    if (menuRect.width >= 40 && menuRect.width <= 100 &&
                        gameRect.left >= menuRect.right - 2) {
                        menu.style.setProperty('display', 'none', 'important');
                    }
                    // An unrelated visible sibling must not invalidate a game
                    // already aligned to the left edge (its own menu is on the right).
                    cropped = cropped || getComputedStyle(menu).display === 'none';
                }

                const width = gameWidth();
                if (cropped && notify && width >= 160 && width <= 1200 &&
                    Math.abs(width - reportedWidth) > 1) {
                    reportedWidth = width;
                    window.chrome?.webview?.postMessage(
                        'grancypher:game-width:' + width.toFixed(2) + ':' + window.innerWidth.toFixed(2));
                }
                return cropped && width >= 160 && width <= 1200 && game.getBoundingClientRect().left <= 2;
            };

            window.__grancypherFitGame = () => {
                if (!apply(false)) return null;
                return gameWidth();
            };

            // The game changes CSS zoom for its Size setting. GranBlue POPUP
            // reads the same zoom on resize; observe the zoom style as well so
            // this still works when WebView2 does not emit a window resize.
            const zoomHostSelector = '#mobage-game-container, #gree-game-container, .slide-menu, #wrapper';
            let zoomElements = [];
            let lastZoom = null;
            let lastGameWidth = null;
            let sizeRequestUntil = 0;
            let sizeRequestUrl = '';
            const hasSizeRequest = () => performance.now() < sizeRequestUntil &&
                location.href === sizeRequestUrl;
            const readZoom = () => {
                // The middle Size preset may remove inline zoom entirely (100%).
                // Read computed zoom even then, instead of assuming the large preset.
                const element = document.querySelector(zoomHostSelector);
                const value = element ? parseFloat(getComputedStyle(element).zoom) : null;
                return Number.isFinite(value) && value > 0 ? value : null;
            };
            const onZoomChanged = () => {
                const zoom = readZoom();
                const width = gameWidth();
                if (width == null) return;
                if (lastGameWidth == null) { lastZoom = zoom; lastGameWidth = width; return; }
                const zoomChanged = zoom != null && lastZoom != null && Math.abs(zoom - lastZoom) >= 0.02;
                if (!zoomChanged && Math.abs(width - lastGameWidth) <= 1) return;
                lastZoom = zoom;
                lastGameWidth = width;
                // Restoring a saved Size during navigation also changes zoom.
                // Only a footer click authorizes bypassing page-load auto fitting.
                window.chrome?.webview?.postMessage(hasSizeRequest()
                    ? 'grancypher:game-size-changed' : 'grancypher:game-layout-changed');
            };
            const zoomObserver = new MutationObserver(onZoomChanged);
            const watchZoomElement = () => {
                const elements = [...document.querySelectorAll(zoomHostSelector)];
                if (elements.length === zoomElements.length &&
                    elements.every((element, index) => element === zoomElements[index])) return;
                // Size can replace the container instead of changing its style.
                // Compare against the old baseline before adopting the new nodes.
                if (elements.length) onZoomChanged();
                zoomObserver.disconnect();
                zoomElements = elements;
                // Keep the previous Size across asynchronous removal/recreation.
                // Resetting it during the empty gap turns the restored canvas into
                // an initial page-load report, which the optional crop switch ignores.
                for (const element of elements) zoomObserver.observe(element,
                    { attributes: true, attributeFilter: ['style', 'class'] });
            };
            window.addEventListener('resize', onZoomChanged);

            // Choosing a Size is an explicit fit request, including selecting the
            // already-active preset. It must not depend on page-load auto cropping
            // or on the game retaining its old DOM/zoom during the transition.
            document.addEventListener('click', event => {
                const button = event.target instanceof Element ? event.target.closest(
                    '#treasure-footer .btn-treasure-footer-setting.size1, ' +
                    '#treasure-footer .btn-treasure-footer-setting.size2, ' +
                    '#treasure-footer .btn-treasure-footer-setting.size3') : null;
                if (!button) return;
                sizeRequestUntil = performance.now() + 3000;
                sizeRequestUrl = location.href;
                setTimeout(() => {
                    if (hasSizeRequest())
                        window.chrome?.webview?.postMessage('grancypher:game-size-changed');
                }, 0);
            }, true);
            // A route transition ends the explicit request, even if the game
            // returns to the same URL before the Size transition timeout expires.
            const clearSizeRequest = () => { sizeRequestUntil = 0; };
            window.addEventListener('hashchange', clearSizeRequest);
            window.addEventListener('popstate', clearSizeRequest);

            function gameWidth() {
                const game = gameContainer();
                const wrapper = game?.id === 'wrapper' ? game : game?.querySelector('#wrapper');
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
            setInterval(() => { apply(); watchZoomElement(); onZoomChanged(); }, 500);
            document.addEventListener('DOMContentLoaded', watchZoomElement, { once: true });
            apply();
            watchZoomElement();
        })();
        """;

    public static async Task<GameViewportSize?> ReapplyAsync(CoreWebView2 webView)
    {
        // Repair a loaded document too, including mobile layouts without a platform container.
        // The script is idempotent, so this does not install duplicate timers or listeners.
        await webView.ExecuteScriptAsync(GameViewportScript);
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
        return content is >= 160 and <= 1200 && viewport > 0
            ? new GameViewportSize(content, viewport) : null;
    }

    public static async Task RegisterAsync(CoreWebView2 webView)
    {
        // CSS page zoom needs the displayed canvas boundary, rather than the
        // game's unscaled offset/width formula. Patch only the response module;
        // do not install a global AMD hook or persist the modified asset.
        if (!NativeBrowserZoom.IsEnabled && GameInputBoundaryService.IsEnabled)
        {
            try { await GameInputBoundaryService.RegisterAsync(webView, AppServices.Log); }
            catch (Exception ex) { AppServices.Log($"Map input boundary correction unavailable: {ex.Message}"); }
        }
        await webView.AddScriptToExecuteOnDocumentCreatedAsync(IdentityResizeGuardScript);
        await webView.AddScriptToExecuteOnDocumentCreatedAsync(GameViewportScript);
    }
}

public readonly record struct GameViewportSize(double ContentWidth, double ViewportWidth);
