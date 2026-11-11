// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/page_script.h"

namespace grancypher {
std::string BuildScrollbarVisibilityScript(bool hidden) {
  // CEF 156 accepts Emulation.setScrollbarsHidden but still paints native
  // overlay thumbs. Only override the hidden state; visible pages keep the
  // native overlay theme and never receive a custom scrollbar width/track.
  return std::string(R"JS((() => {
    window.__grancypherScrollbarsHidden = )JS") + (hidden ? "true" : "false") + R"JS(;
    const apply = () => {
      const id = 'grancypher-hidden-scrollbars';
      let style = document.getElementById(id);
      if (!window.__grancypherScrollbarsHidden) { style?.remove(); return; }
      if (!document.documentElement) return;
      if (!style) {
        style = document.createElement('style'); style.id = id;
        style.textContent = '*{scrollbar-width:none!important}*::-webkit-scrollbar{display:none!important}';
        document.documentElement.appendChild(style);
      }
    };
    apply();
    if (!document.documentElement && !window.__grancypherScrollbarRootObserver) {
      const observer = new MutationObserver(() => {
        if (!document.documentElement) return;
        apply(); observer.disconnect();
        window.__grancypherScrollbarRootObserver = null;
      });
      window.__grancypherScrollbarRootObserver = observer;
      observer.observe(document, {childList:true});
    }
  })();)JS";
}

namespace {

// ===========================================================================
// 消息通道
// ===========================================================================
//
// 旧版用 `window.chrome.webview.postMessage(string)` 单向发消息给宿主。
// CEF 的等价物是 `CefMessageRouter` 注入的 `window.cefQuery({request})`。
//
// 两个实现细节：
//
//   1. cefQuery 的 onSuccess / onFailure **是可选的**（见 wrapper 里的参数
//      校验：只有 HasValue 时才检查类型），所以这里不传回调。
//   2. 通道没装上（脚本被注入到了非主框架、或者 renderer 侧路由还没建好）
//      时 cefQuery 不存在，必须 try/catch 吞掉——不能因为上报失败把游戏页
//      的脚本搞崩。

constexpr char kScriptTemplate[] = R"JS(
(function () {
  'use strict';

  // ---------------------------------------------------------------------
  // 0. 文本输入焦点上报（所有页面）
  // ---------------------------------------------------------------------
  // 光标落在输入框里时，宿主的快捷键必须让位：单键绑定（比如把 R 绑成
  // 刷新）否则会把打字吃掉。这里只上报「焦点是不是在可输入元素上」，
  // 拦不拦由宿主决定（见 page_bridge.cc 与 cef_host.cc 的 OnPreKeyEvent）。
  if (!window.__grancypherEditableFocusInstalled) {
    window.__grancypherEditableFocusInstalled = true;
    const postEditableFocus = message => {
      try {
        if (typeof window.cefQuery === 'function') window.cefQuery({ request: message });
      } catch (error) { /* 宿主没接通道时静默忽略 */ }
    };
    const isTextInput = element => {
      if (!element || element.nodeType !== 1) return false;
      if (element.isContentEditable) return true;
      if (element.tagName === 'TEXTAREA') return true;
      if (element.tagName === 'INPUT') {
        const type = (element.getAttribute('type') || 'text').toLowerCase();
        return ['button', 'checkbox', 'color', 'file', 'hidden', 'image',
                'radio', 'range', 'reset', 'submit'].indexOf(type) === -1;
      }
      return false;
    };
    // 焦点在 shadow DOM 里时 document.activeElement 只给到宿主元素，
    // 递归取到真正持焦点的那个，否则里面的输入框认不出来。
    const activeElementDeep = () => {
      let element = document.activeElement;
      while (element && element.shadowRoot && element.shadowRoot.activeElement) {
        element = element.shadowRoot.activeElement;
      }
      return element;
    };
    const focusedTextInput = () =>
        document.designMode === 'on' || isTextInput(activeElementDeep());
    let reported = null;
    const reportEditableFocus = () => {
      const editable = focusedTextInput();
      if (editable === reported) return;
      reported = editable;
      postEditableFocus('grancypher:page-editable:' + (editable ? '1' : '0'));
    };
    // focusout 时 activeElement 还没换到新元素，延后一拍再读。
    document.addEventListener('focusin', reportEditableFocus, true);
    document.addEventListener('focusout',
        () => setTimeout(reportEditableFocus, 0), true);
    window.addEventListener('load', reportEditableFocus, { once: true });
    // 兜底：焦点元素被直接摘掉时 Chromium 不一定派发 focusout，轮询一次
    // 自己的状态，避免宿主一直以为还在输入（快捷键会一直让位）。
    setInterval(reportEditableFocus, 1000);
    reportEditableFocus();
  }

  // ---------------------------------------------------------------------
  // 1. 交互开关：元素拖拽 / 右键菜单（所有页面）
  // ---------------------------------------------------------------------
  window.__grancypherElementDraggingEnabled = __ELEMENT_DRAGGING__;
  if (!window.__grancypherDragGuardInstalled) {
    window.__grancypherDragGuardInstalled = true;
    window.addEventListener('dragstart', event => {
      if (!window.__grancypherElementDraggingEnabled) event.preventDefault();
    }, true);
  }
  window.__grancypherContextMenusDisabled = __CONTEXT_MENUS_DISABLED__;
  if (!window.__grancypherContextMenuGuardInstalled) {
    window.__grancypherContextMenuGuardInstalled = true;
    window.addEventListener('contextmenu', event => {
      if (window.__grancypherContextMenusDisabled) event.preventDefault();
    }, true);
  }

  // ---------------------------------------------------------------------
  // 2. 身份验证对话框 resize 守卫
  // ---------------------------------------------------------------------
  // 宿主在弹窗出现时会临时撑宽窗口，关闭后收回。这一收一放会派发 resize，
  // GBF 收到 resize 会重排游戏画面。守卫把这段窗口期内的 resize 吞掉。
  if (!window.__grancypherIdentityResizeGuard) {
    const guard = { active: false, until: 0 };
    window.__grancypherIdentityResizeGuard = guard;
    window.addEventListener('resize', event => {
      // GBF's set-window-resize-handler reloads the document on every width
      // change. Remove only that known property handler before dispatch reaches
      // it; other resize listeners (including canvas/zoom updates) still run.
      // Do not cancel navigation or suppress resize on login/payment pages.
      if (location.hostname === '__GAME_HOST__') {
        const handler = window.onresize;
        if (typeof handler === 'function' &&
            /^function\s*\(\s*\)\s*\{\s*window\.document\.webkitIsFullScreen\s*\|\|\s*[\w$]+\s*===\s*window\.innerWidth\s*\|\|\s*window\.location\.reload\(\s*\)\s*;?\s*\}$/.test(
                Function.prototype.toString.call(handler))) {
          window.onresize = null;
        }
      }
      if (guard.active || performance.now() < guard.until)
        event.stopImmediatePropagation();
    }, true);
  }

  // ---------------------------------------------------------------------
  // 3. 游戏视口适配（只有游戏页需要）
  // ---------------------------------------------------------------------
  if (location.hostname !== '__GAME_HOST__') return;
  // Mobage chooses FedCM when IdentityCredential is available. Use its
  // popup login flow on the game page to avoid the failing FedCM handoff.
  Object.defineProperty(window, 'IdentityCredential', { value: undefined });
  // 只用于在 DevTools 里确认注入的是哪一版配置；脚本自己不做决策。
  window.__grancypherAutoCrop = __AUTO_CROP__;
  if (window.__grancypherFitGame) {
    window.__grancypherFitGame();
    return;
  }

  const post = message => {
    try {
      if (typeof window.cefQuery === 'function') window.cefQuery({ request: message });
    } catch (error) { /* 宿主没接通道时静默忽略 */ }
  };

  // Match the document-start layout rules used by GranBlue POPUP.
  // No :has() here: with these rules on the page every DOM mutation during a
  // battle triggers a near-document-wide style recalc (5-6x the cost of the
  // class selectors) and the frame rate collapses. Class rules plus the
  // width-based menu hide in apply() cover the same cases.
  const platformRail = '._2BWqQOPyLjOBWS8uhzI9ht:nth-of-type(1),' +
      '._3CTtyx1weTpsYWGGPfcPYc:nth-of-type(1),._gpf-navL:nth-of-type(1)';
  const gameRail = '#prt-submenu-contents,#cnt-submenu-navi-vertical';
  const popupZoomHost = '#mobage-game-container,#gree-game-container,.slide-menu';
  const popupModeKey = '__grancypherPopupWidthMode';
  let fitMode = __GAME_FIT_MODE__;
  let popupMode = Number(sessionStorage.getItem(popupModeKey) ?? -1);
  if (popupMode === 2) {
    // Older sessions used this mode to show the platform sidebar.
    popupMode = 1;
    sessionStorage.setItem(popupModeKey, String(popupMode));
  }
  let popupZoom = 0;
  let firstPopupHeight = 0;
  let previousPopupWidth = 0;
  let authenticationLayout = false;

  const style = document.createElement('style');
  style.textContent = `
      ${platformRail} { display: none !important; }
      #gree-ui-wrapper { display: none !important; }
      /* Mobile pages can render the game directly without a platform container. */
      body > #wrapper {
          margin-left: 0 !important;
      }
      #gree-game-container, .slide-menu, .SdEyhW_kE0xoDznTZ5Wr-:nth-of-type(2) {
          margin-left: 0 !important;
      }
  `;
  const installStyle = () => {
    if (!document.documentElement) return false;
    document.documentElement.appendChild(style);
    return true;
  };
  const showPopupRails = () => {
    const root = document.documentElement;
    if (root) root.dataset.grancypherPopupWidth = String(popupMode);
  };
  style.textContent += `
      :root[data-grancypher-popup-width="0"] :is(${gameRail}) {
          display: none !important;
      }
      :root[data-grancypher-popup-width="1"] :is(${gameRail}) {
          display: block !important;
      }
  `;
  if (!installStyle()) {
    const styleObserver = new MutationObserver(() => {
      if (installStyle()) styleObserver.disconnect();
    });
    styleObserver.observe(document, { childList: true });
  }

  const popupWidths = zoom => [320 * zoom, 704 * zoom];
  const readPopupZoom = () => {
    const hosts = [...document.querySelectorAll(popupZoomHost)];
    const styledHost = hosts.find(element => element.style.zoom);
    // Like POPUP, wait for the initial inline game zoom. Once a mode is
    // active, a Size change can remove that inline value to return to 100%.
    const wrapper = document.getElementById('wrapper');
    const host = styledHost || (popupMode >= 0 ? hosts[0] : null) ||
        (fitMode !== 0 ? hosts[0] || wrapper : null);
    if (!host || !wrapper) return 0;
    const zoom = parseFloat(getComputedStyle(host).zoom);
    return Number.isFinite(zoom) && zoom >= 0.5 && zoom <= 2 ? zoom : 0;
  };
  const isAuthenticationPage = () => location.hash.includes('#authentication') ||
      ((!location.hash || location.hash.includes('#top')) && !document.getElementById('submenu'));
  const popupWidth = () => {
    if (!popupZoom) return null;
    const width = popupWidths(popupZoom)[popupMode];
    // POPUP's outer-window values include 16 px of frame. Grancypher
    // accounts for its own frame and tool rail on the host side.
    return isAuthenticationPage() ? Math.max(480, width) : width;
  };
  const fitWidth = () => {
    const preset = popupWidth();
    const right = gameRightEdge();
    if (preset == null && right == null) return null;
    const scrollbar = Math.max(0, window.innerWidth - document.documentElement.clientWidth);
    return Math.ceil(Math.max(preset ?? 0, (right ?? 0) + 1) + scrollbar);
  };
  const selectPopupWidth = () => {
    const previousWidth = previousPopupWidth || popupWidth();
    const width = window.innerWidth;
    const [compact, standard] = popupWidths(popupZoom);
    if (width < previousWidth - 1) {
      popupMode = width < standard ? 0 : 1;
    } else if (width > previousWidth + 1) {
      popupMode = width > compact ? 1 : 0;
    }
    sessionStorage.setItem(popupModeKey, String(popupMode));
    showPopupRails();
  };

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
          gameRect.left >= menuRect.right - 2 &&
          (menu.style.getPropertyValue('display') !== 'none' ||
           menu.style.getPropertyPriority('display') !== 'important')) {
        menu.style.setProperty('display', 'none', 'important');
      }
      // An unrelated visible sibling must not invalidate a game
      // already aligned to the left edge (its own menu is on the right).
      cropped = cropped || getComputedStyle(menu).display === 'none';
    }

    const width = fitWidth();
    if ((popupZoom || cropped) && notify && width >= 160 && width <= 2000 &&
        Math.abs(width - reportedWidth) > 1) {
      reportedWidth = width;
      post('grancypher:game-width:' + width.toFixed(2) + ':' + window.innerWidth.toFixed(2));
    }
    return cropped && width >= 160 && width <= 1200 && game.getBoundingClientRect().left <= 2;
  };

  window.__grancypherFitGame = () => {
    if (!apply(false)) return null;
    return fitWidth();
  };

  // 宿主主动要求重新适配时调用：量一次并把结果按「强制 / 非强制」上报。
  window.__grancypherRefit = (force, fromWindowDrag) => {
    if (popupZoom) {
      if (fromWindowDrag && fitMode === 0) selectPopupWidth();
      const width = fitWidth();
      post('grancypher:popup-fit:' + width.toFixed(2) + ':' +
           window.innerWidth.toFixed(2) + ':' + firstPopupHeight.toFixed(2));
      firstPopupHeight = 0;
      previousPopupWidth = width;
      return width;
    }
    const content = window.__grancypherFitGame();
    if (content == null) return null;
    post((force ? 'grancypher:game-fit-now:' : 'grancypher:game-refit:') +
         content.toFixed(2) + ':' + window.innerWidth.toFixed(2));
    return content;
  };

  const zoomHostSelector = '#mobage-game-container, #gree-game-container, .slide-menu, #wrapper';
  let zoomElements = [];
  // Width reports update the host's layout cache without requesting a fit.
  let layoutFrame = 0;
  const scheduleLayout = () => {
    if (layoutFrame) return;
    layoutFrame = requestAnimationFrame(() => {
      layoutFrame = 0;
      watchZoomElement();
      const zoom = readPopupZoom();
      const auth = isAuthenticationPage();
      if (!zoom) popupZoom = 0;
      if (zoom && (zoom !== popupZoom || auth !== authenticationLayout)) {
        authenticationLayout = auth;
        if (popupMode !== 0 && popupMode !== 1) {
          popupMode = 0;
          // The host adds its own window chrome to the initial game height.
          firstPopupHeight = 640 * zoom;
          sessionStorage.setItem(popupModeKey, '0');
        }
        if (fitMode !== 0) popupMode = fitMode - 1;
        popupZoom = zoom;
        showPopupRails();
        post('grancypher:popup-layout-changed');
      }
      apply();
    });
  };
  window.__grancypherSetGameFitMode = mode => {
    if (fitMode === mode) return;
    fitMode = mode;
    const automaticMode = sessionStorage.getItem(popupModeKey) === '1' ? 1 : 0;
    popupMode = mode === 0 ? automaticMode : mode - 1;
    previousPopupWidth = 0;
    showPopupRails();
    if (popupZoom) post('grancypher:popup-layout-changed');
    scheduleLayout();
  };
  const zoomObserver = new MutationObserver(scheduleLayout);
  const observedWidths = new WeakMap();
  const sizeObserver = new ResizeObserver(entries => {
    // Battle content may change height on every frame; fitting only uses width.
    let changed = false;
    for (const entry of entries) {
      const width = entry.contentRect.width;
      if (observedWidths.get(entry.target) !== width) changed = true;
      observedWidths.set(entry.target, width);
    }
    if (changed) scheduleLayout();
  });
  const watchZoomElement = () => {
    const elements = [...document.querySelectorAll(zoomHostSelector)];
    if (elements.length === zoomElements.length &&
        elements.every((element, index) => element === zoomElements[index])) return;
    zoomObserver.disconnect();
    sizeObserver.disconnect();
    zoomElements = elements;
    for (const element of elements) {
      zoomObserver.observe(element,
        { attributes: true, attributeFilter: ['style', 'class'] });
      sizeObserver.observe(element);
    }
  };
  window.addEventListener('resize', scheduleLayout);

  // The host waits for the selected preset to settle before measuring it.
  document.addEventListener('click', event => {
    if (!event.isTrusted) return;
    const button = event.target instanceof Element ? event.target.closest(
      '#treasure-footer .btn-treasure-footer-setting.size1, ' +
      '#treasure-footer .btn-treasure-footer-setting.size2, ' +
      '#treasure-footer .btn-treasure-footer-setting.size3') : null;
    if (button) post('grancypher:game-size-changed');
  }, true);

  function gameRightEdge() {
    const game = gameContainer();
    const wrapper = game?.id === 'wrapper' ? game : game?.querySelector('#wrapper');
    if (!game || !wrapper) return null;
    // Use viewport coordinates so the target includes any left inset.
    return wrapper.getBoundingClientRect().right + window.scrollX;
  }

  const observer = new MutationObserver(records => {
    // Battle effects mutate descendants constantly. Only rediscover observers
    // when a watched container disappears or a relevant container is inserted.
    if (zoomElements.some(element => !element.isConnected) ||
        records.some(record => [...record.addedNodes].some(node =>
          node.nodeType === 1 && (node.matches(zoomHostSelector) ||
            node.querySelector(zoomHostSelector))))) scheduleLayout();
  });
  observer.observe(document, { childList: true, subtree: true });
  document.addEventListener('DOMContentLoaded', scheduleLayout, { once: true });
  window.addEventListener('load', scheduleLayout, { once: true });
  window.addEventListener('hashchange', scheduleLayout);
  window.addEventListener('popstate', scheduleLayout);
  document.addEventListener('visibilitychange', () => {
    if (!document.hidden) scheduleLayout();
  });
  scheduleLayout();
})();
)JS";

// 旧版 `RegisterInteractionSettingsAsync` 的等价物：只改一个全局开关，
// 不重装监听器。
constexpr char kElementDraggingTemplate[] = R"JS(
(function () {
  window.__grancypherElementDraggingEnabled = __ELEMENT_DRAGGING__;
})();
)JS";

constexpr char kContextMenuTemplate[] = R"JS(
(function () {
  window.__grancypherContextMenusDisabled = __CONTEXT_MENUS_DISABLED__;
})();
)JS";

constexpr char kRefitTemplate[] = R"JS(
(function () {
  try {
    if (typeof window.__grancypherRefit === 'function') window.__grancypherRefit(__FORCE__, __WINDOW_DRAG__);
  } catch (error) { /* 页面没装脚本时什么也不做 */ }
})();
)JS";

// 扩展「当前页面」垫片。同一份脚本投两个地方：界面页（popup / 侧栏）由内核在
// document-start 注入，service worker 和后台页由角标轮询经 CDP 每 1.5 秒投一次
// （见 extension_badge.cc）。为什么要装：见 page_script.h 里
// BuildExtensionUiShimScript 的注释和 docs/12 第六节。
//
// 两条纪律：
//   * 只改「用户在看哪个页面」这一类答案，以及关于扩展界面页的事件。其余查询
//     原样返回——替扩展虚构它没问过的东西，才是真正会出事的地方。
//   * 全程 try/catch。这是扩展页面和扩展后台的启动路径，垫片装不上顶多回到
//     今天的行为，不能把 popup 弄崩。
constexpr char kExtensionUiShimTemplate[] = R"JS(
// chrome.debugger 的 attached 标志垫片。装在 tabs 垫片**之前**，因为 tabs 那一段
// 会为了等 chrome.tabs 挂上来而反复早退，debugger 不该跟着它一起挨等。
//
// 为什么要改这一个布尔：2026-11-02 两份实测（受控实例 probe_tarou_native_debugger.py
// + 用户实机 probe_live_tarou_state.py）都量到——网页 tab 在 `getTargets()` 里
// **一上来就是 attached=true**，扩展自己 detach 之后还是 true，而同一次列表里别的
// 扩展 worker 报的是 false。也就是说这个标志在 page 目标上根本不反映会话状态，
// 恒为真。而太郎这类扩展拿它做去重：
//
//     (await getTargets()).some(t => t.tabId === e && t.attached) || await attach(t)
//     await sendCommand(t, 'Network.enable')
//
// 标志恒真 ⇒ 永远跳过 attach ⇒ sendCommand 报 "Debugger is not attached to the tab
// with id: N."（逐字复现太郎那句，实测就是这个错）⇒ Network.enable 从没发出去 ⇒
// 战斗帧一帧都收不到，面板上的贡献度停在旧数据。改内核不在范围内（见
// docs/04），所以在扩展自己的上下文里把它收回真 Chrome 的语义：**只有本上下文
// 自己 attach 成功过的目标才算 attached**。
//
// 边界：只动 page 类型的目标，worker 那些原样返回（实测它们的标志是真的）；
// attach/detach 仍走原生，所以别的客户端（外部 DevTools）真占着某个 tab 时，
// 扩展照样在 attach 上撞到 "Another debugger is already attached"，跟 Chrome 一致。
// 唯一的语义损失是跨上下文看别的上下文的 attach 状态——太郎只有 background 一处
// 调 getTargets（全仓库 grep 过），这条今天也用不上。
(function installDebugger() {
  try {
    const dbg = globalThis.chrome && globalThis.chrome.debugger;
    if (!dbg || typeof dbg.getTargets !== 'function') return;
    // 哨兵同 tabs 那段：角标轮询会把整段脚本反复投进同一个 service worker，
    // 包两层 attach 会把会话表搞乱。计数与表都挂 globalThis，理由见下面
    // install() 的注释。
    if (globalThis.__grancypherExtDbgShimmed === true) return;
    const mine = globalThis.__grancypherExtDbgMine ||
        (globalThis.__grancypherExtDbgMine = new Set());
    const idOf = target => {
      if (!target) return null;
      if (target.tabId !== undefined && target.tabId !== null) return target.tabId;
      return target.targetId !== undefined ? target.targetId : null;
    };
    const rawAttach = dbg.attach;
    const rawDetach = dbg.detach;
    const rawGetTargets = dbg.getTargets;
    if (typeof rawAttach !== 'function' || typeof rawDetach !== 'function') return;
    globalThis.__grancypherExtDbgShimmed = true;

    // attach/detach 两种写法（回调 / Promise）都得保住，成没成要在两条路上各自
    // 记账——表错了比没有表更糟：会跟着抛「重复 attach」的假错。
    const settle = (name, original, onDone) => {
      dbg[name] = function () {
        const args = Array.prototype.slice.call(arguments);
        const last = args[args.length - 1];
        const callback = typeof last === 'function' ? args.pop() : null;
        const run = () => Promise.resolve()
            .then(() => original.apply(dbg, args))
            .then(() => onDone(args, null));
        if (!callback) {
          return run().catch(error => {
            onDone(args, error);
            throw error;
          });
        }
        run().then(value => callback(value), error => {
          onDone(args, error);
          callback();
        });
        return undefined;
      };
    };
    settle('attach', rawAttach, (args, error) => {
      const id = idOf(args[0]);
      // 只在成功时记一条。失败**不能删**：attach 报
      // "Another debugger is already attached" 时，很可能是我们自己还挂着，
      // 删掉就等于把活的会话谎报成 false，扩展会再 attach 一次、再撞一次错——
      // 正好是这块垫片要治的那个病。
      if (id !== null && !error) mine.add(id);
    });
    settle('detach', rawDetach, (args, error) => {
      const id = idOf(args[0]);
      // detach 失败（比如早被别的客户端抢走）就别删：还挂着就得继续报 true。
      if (id !== null && !error) mine.delete(id);
    });
    // 目标关了、标签页被别的 DevTools 抢了，内核会 onDetach 叫醒我们；这时候
    // 表里再留着就是谎报 attached=true，正好是要治的那个病。
    if (dbg.onDetach && typeof dbg.onDetach.addListener === 'function') {
      dbg.onDetach.addListener(target => {
        const id = idOf(target);
        if (id !== null) mine.delete(id);
      });
    }
    dbg.getTargets = function () {
      const args = Array.prototype.slice.call(arguments);
      const last = args[args.length - 1];
      const callback = typeof last === 'function' ? args.pop() : null;
      const run = () => Promise.resolve()
          .then(() => rawGetTargets.apply(dbg, args))
          .then(list => (list || []).map(target => (target && target.type === 'page')
              ? Object.assign({}, target, { attached: mine.has(idOf(target)) })
              : target));
      if (!callback) return run();
      run().then(list => callback(list), () => callback());
      return undefined;
    };
  } catch (error) {
    // 装失败只是回到今天的行为（太郎继续收不到帧），不能把扩展后台弄崩。
    try { globalThis.__grancypherExtDbgShimmed = 'failed'; } catch (e) {}
  }
})();
// 垫片以 globalThis.__grancypherExtUiShimmed 为哨兵，探针读它就能分清「注入通路
// 断了」和「装上了但没生效」。它在同一个上下文里只装一次：角标轮询会把同一段脚本
// 反复投进 service worker，装两遍就会把 tabs.query 包成两层、三层。
(function install() {
  try {
    // __grancypherExtUiShimmed 记的是「装到哪一步」：true = 装上了；
    // 'no-tabs-api' = 重试到上限还没等到 API；'entered' = 已经有一条重试链在跑；
    // 属性不存在 = 整段就没执行（注入路径被拦了）。探针靠这几种值区分接线断在
    // 哪。状态只认这三个终态，重试计数也必须挂在 globalThis 上：CDP 每一轮丢进
    // 来的是一份**新的**脚本，函数对象上的计数活不过一次求值。
    const state = globalThis.__grancypherExtUiShimmed;
    if (state === undefined) globalThis.__grancypherExtUiShimmed = 'entered';
    else if (state !== 'entered') return;
    const ext = globalThis.chrome;
    const tabs = ext && ext.tabs;
    if (!tabs || typeof tabs.query !== 'function') {
      // 实测 document-start 这一拍 chrome.tabs **还没挂上来**（上下文刚建好
      // 时内核还没给这个扩展页面装绑定）。所以用页面自己的定时器重试，
      // 不回头再进内核一次：那样要么在渲染进程里造计时器，要么让外壳去
      // 猜时机，两条都比在这里等更贵。200 次 × 16ms ≈ 3.2 秒，够了。
      const tries = (globalThis.__grancypherExtUiShimTries || 0) + 1;
      globalThis.__grancypherExtUiShimTries = tries;
      if (tries < 200) {
        setTimeout(install, 16);
        return;
      }
      globalThis.__grancypherExtUiShimmed = 'no-tabs-api';
      return;
    }
    globalThis.__grancypherExtUiShimmed = true;
    // 第几拍才等到 API：0 = 投进来当场就有。这个数决定我们是不是抢在扩展
    // 自己的第一次查询之前装上了，探针会把它读出来。
    if (globalThis.__grancypherExtUiShimTries === undefined) {
      globalThis.__grancypherExtUiShimTries = 0;
    }
    // 外壳认定的活动窗格 URL。空串 = 外壳没告诉我们：service worker 那一路就
    // 是空（角标轮询跑在工作线程上，为了一个提示去开一条跨线程通路读活动窗格
    // 的 URL 不划算），那就只靠「非扩展界面 + active」来挑。
    const CURRENT_PAGE_URL = __CURRENT_PAGE_URL__;
    const windows = ext && ext.windows;
    const rawQuery = tabs.query.bind(tabs);
    const rawGetWindow = windows && typeof windows.get === 'function'
        ? windows.get.bind(windows) : null;
    // 我自己（内核把我算成一个标签页）。真 Chrome 里 getCurrent 返回
    // undefined，me 就一直是 null，整个垫片自动变成空操作。service worker 同样
    // 没有自己的 tab，那一路全靠 URL 前缀认界面页——前提是先问到的标签页里
    // 带 url（没有 `tabs` 权限就读不到，垫片自动变成空操作，回到今天的行为）。
    let me = null;
    // 用户真正在看的网页 tab。
    let webTab = null;
    let pending = null;
    // 最近一次认出来的扩展界面 tab / window。SW 里没有 me，事件和
    // windows.getAll 只能靠这两张表判断「这条根本不该发给扩展」。
    let uiTabIds = new Set();
    let uiWindowIds = new Set();

    const isUiTab = tab => !!tab && (
        String(tab.url || '').indexOf('chrome-extension://') === 0 ||
        (!!me && tab.id === me.id));

    const pickWebTab = list => {
      const web = (list || []).filter(tab => tab && !isUiTab(tab));
      if (!web.length) return null;
      return web.filter(tab => CURRENT_PAGE_URL && tab.url === CURRENT_PAGE_URL)[0] ||
          web.filter(tab => tab.active)[0] || web[web.length - 1];
    };

    const resolve = () => {
      if (!pending) {
        pending = Promise.resolve()
            .then(() => typeof tabs.getCurrent === 'function'
                ? tabs.getCurrent() : undefined)
            .then(own => {
              me = own && typeof own.id === 'number' ? own : null;
              return rawQuery({});
            })
            .then(list => {
              webTab = pickWebTab(list);
              const uiTabs = (list || []).filter(isUiTab);
              uiTabIds = new Set(uiTabs.map(tab => tab.id));
              uiWindowIds = new Set(uiTabs.map(tab => tab.windowId));
            })
            // 认不清就作废，下次查询重新认一遍；留着一条失败的 Promise 等于
            // 垫片这辈子都只回答 null。
            .catch(() => { pending = null; });
      }
      return pending;
    };

    const CURRENT_PAGE_FILTERS =
        ['active', 'lastFocusedWindow', 'currentWindow', 'windowId'];
    const asksCurrentPage = filter => !!filter && CURRENT_PAGE_FILTERS.some(
        key => filter[key] !== undefined);

    const rewrite = (filter, list) => {
      const found = list || [];
      if (!asksCurrentPage(filter) || !found.some(isUiTab)) return found;
      const web = found.filter(tab => !isUiTab(tab));
      if (web.length) return web;
      // 答案里只剩扩展界面，得换成真正的网页 tab。这里重认一次而不是直接给
      // 缓存：popup 开着的时候游戏页可能已经导航走了，缓存里的 URL 是旧的。
      pending = null;
      return resolve().then(() => (webTab ? [webTab] : found));
    };

    // chrome.* 同时支持回调和 Promise 两种写法，包一层要两种都保住。
    const wrap = (owner, name, transform) => {
      const original = owner[name];
      if (typeof original !== 'function') return;
      owner[name] = function () {
        const args = Array.prototype.slice.call(arguments);
        const last = args[args.length - 1];
        const callback = typeof last === 'function' ? args.pop() : null;
        const run = () => resolve().then(() => original.apply(owner, args))
            .then(value => transform(value, args));
        if (!callback) return run();
        run().then(value => callback(value), () => callback());
        return undefined;
      };
    };

    // 关于扩展界面页的通知，真 Chrome 根本不会发（界面页不是标签页），这里也
    // 不让扩展收到。注意 removeListener 要能摘掉我们换进去的那个包装，否则
    // 扩展「先加后删」之后还会被叫醒一遍。
    const swallow = (event, mine) => {
      if (!event || typeof event.addListener !== 'function') return;
      const add = event.addListener.bind(event);
      const remove = event.removeListener.bind(event);
      const has = event.hasListener ? event.hasListener.bind(event) : null;
      const guards = new WeakMap();
      event.addListener = listener => {
        if (typeof listener !== 'function') return add(listener);
        const guard = function () {
          if (!mine(arguments)) listener.apply(null, arguments);
        };
        guards.set(listener, guard);
        return add(guard);
      };
      event.removeListener = listener => {
        const guard = guards.get(listener);
        guards.delete(listener);
        return remove(guard || listener);
      };
      if (has) event.hasListener = listener => has(guards.get(listener) || listener);
    };

    // 「这条说的是界面页吗」。界面页自己拿 me 比，SW 没有 me，只能拿最近一次
    // 认出来的那两张表比。
    const isUiTabId = id => (!!me && id === me.id) || uiTabIds.has(id);
    const isUiWindowId = id => (!!me && id === me.windowId) || uiWindowIds.has(id);
    const toWebWindow = win => {
      if (!win || !webTab || !rawGetWindow || !isUiWindowId(win.id)) return win;
      return Promise.resolve(rawGetWindow(webTab.windowId))
          .then(found => found || win).catch(() => win);
    };

    wrap(tabs, 'query', (list, args) => rewrite(args[0], list));
    wrap(tabs, 'get', tab => (tab && webTab && isUiTabId(tab.id)) ? webTab : tab);
    if (windows) {
      wrap(windows, 'getAll', list => (list || []).filter(
          win => win && !isUiWindowId(win.id)));
      wrap(windows, 'getCurrent', toWebWindow);
      wrap(windows, 'getLastFocused', toWebWindow);
      swallow(tabs.onActivated, args => isUiTabId(args[0] && args[0].tabId));
      swallow(tabs.onUpdated, args => isUiTabId(args[0]));
      swallow(windows.onFocusChanged, args => isUiWindowId(args[0]));
      swallow(windows.onRemoved, args => isUiWindowId(args[0]));
    }
  } catch (error) {
    // 装失败只是回到今天的行为，不能影响扩展页面本身。
    try { globalThis.__grancypherExtUiShimmed = 'failed'; } catch (e) {}
  }
})();
)JS";

// 把任意字符串变成 JS 单引号字面量。|text| 来自内核（页面 URL），不是
// 手写的常量，所以逐字符过一遍。控制字符直接丢掉：URL 里出现它只会把整段
// 脚本语法弄坏，没有任何保留价值。
std::string JsStringLiteral(const std::string& text) {
  std::string out = "'";
  for (const char raw : text) {
    const unsigned char c = static_cast<unsigned char>(raw);
    if (c < 0x20) continue;
    switch (c) {
      case '\'': out += "\\'"; break;
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      default: out += static_cast<char>(c);
    }
  }
  out += "'";
  return out;
}

// 把模板里的占位符换成实际值。占位符用 __NAME__ 形式，不会和 JS 语法冲突。
void ReplaceAll(std::string* text,
                const std::string& placeholder,
                const std::string& value) {
  size_t pos = text->find(placeholder);
  while (pos != std::string::npos) {
    text->replace(pos, placeholder.size(), value);
    pos = text->find(placeholder, pos + value.size());
  }
}

}  // namespace

const char kGameHost[] = "game.granbluefantasy.jp";

std::string BuildDocumentStartScript(const PageScriptConfig& config) {
  std::string script = kScriptTemplate;
  ReplaceAll(&script, "__GAME_HOST__", kGameHost);
  ReplaceAll(&script, "__ELEMENT_DRAGGING__",
             config.element_dragging ? "true" : "false");
  ReplaceAll(&script, "__CONTEXT_MENUS_DISABLED__",
             config.context_menus_disabled ? "true" : "false");
  // auto_crop / identity_resize_guard 是宿主侧的决策，脚本不需要读；
  // 但把 auto_crop 挂到 window 上方便在 DevTools 里确认注入的是哪一版配置。
  ReplaceAll(&script, "__AUTO_CROP__", config.auto_crop ? "true" : "false");
  ReplaceAll(&script, "__GAME_FIT_MODE__",
             std::to_string(static_cast<int>(config.game_fit_mode)));
  return BuildScrollbarStyleScript(config.dark_scrollbars) + script;
}

std::string BuildScrollbarStyleScript(bool dark) {
  (void)dark;
  // CSS sizing switches Blink to custom/classic scrollbars. Use the native
  // OverlayScrollbar path instead, and remove our previous injected rules.
  return R"JS((() => {
    document.getElementById('grancypher-page-scrollbars')?.remove();
  })();
  )JS";
}

std::string BuildRefitScript(bool force, bool from_window_drag) {
  std::string script = kRefitTemplate;
  ReplaceAll(&script, "__FORCE__", force ? "true" : "false");
  ReplaceAll(&script, "__WINDOW_DRAG__", from_window_drag ? "true" : "false");
  return script;
}

std::string BuildGameFitModeScript(GameFitMode mode) {
  return "window.__grancypherSetGameFitMode?.(" +
         std::to_string(static_cast<int>(mode)) + ");";
}

std::string BuildElementDraggingScript(bool enabled) {
  std::string script = kElementDraggingTemplate;
  ReplaceAll(&script, "__ELEMENT_DRAGGING__", enabled ? "true" : "false");
  return script;
}

std::string BuildContextMenuScript(bool disabled) {
  std::string script = kContextMenuTemplate;
  ReplaceAll(&script, "__CONTEXT_MENUS_DISABLED__",
             disabled ? "true" : "false");
  return script;
}

std::string BuildExtensionUiShimScript(const std::string& current_page_url) {
  std::string script = kExtensionUiShimTemplate;
  ReplaceAll(&script, "__CURRENT_PAGE_URL__", JsStringLiteral(current_page_url));
  return script;
}

}  // namespace grancypher
