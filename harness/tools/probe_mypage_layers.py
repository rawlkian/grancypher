"""实测 GBF 主页（#mypage）的渲染分层：立绘到底盖住了谁。

用户反馈「人物立绘跑到最上层，把入口按钮全盖住了」，需要分清三种可能：
    1. 我们注入的 CSS（display:none / margin-left:0）把按钮那一层干掉了；
    2. GBF 自己的 Size 缩放让立绘层和按钮层用了不同的缩放基准；
    3. 窗口被自动裁切拖窄后，GBF 换了一套布局，立绘本来就压在按钮上。

做法：用真实账号的 cookie 复制出一个隔离的探针配置，宽窗口打开主页，然后在页面里
    - 打印 zoom / 尺寸链条；
    - 逐条检查我们注入的规则命中了哪些元素；
    - 用 elementsFromPoint 量出立绘和按钮的叠放关系；
    - 截图留证；
    - 临时摘掉我们的 style 再量一次，隔离出「我们的 CSS」的净影响。

只用探针自己创建的窗口，绝不碰真实 Default 配置。
用法：python harness/tools/probe_mypage_layers.py
"""
from __future__ import annotations

import base64
import ctypes
import ctypes.wintypes
import json
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, "harness", "out")
sys.path.insert(0, HERE)
from cdp import CDP  # noqa: E402

REAL_PROFILE = Path(
    "C:/Users/taki/AppData/Local/Grancypher/Profiles/Default")
PROBE_PROFILE = "RenderProbe"
EXE = Path(OUT) / "grancypher_qt.exe"
REPORT = Path(OUT) / "mypage_layers.json"
SHOT_DIR = Path(OUT)

MEASURE_JS = r"""
(() => {
  const num = v => (typeof v === 'number' && isFinite(v)) ? Math.round(v * 100) / 100 : v;
  const rect = el => {
    const r = el.getBoundingClientRect();
    return {x: num(r.x), y: num(r.y), w: num(r.width), h: num(r.height)};
  };
  const describe = el => {
    const cs = getComputedStyle(el);
    return {
      tag: el.tagName.toLowerCase(),
      id: el.id || '',
      cls: (el.className && el.className.toString ? el.className.toString() : '').slice(0, 90),
      pos: cs.position, z: cs.zIndex, zoom: cs.zoom, transform: cs.transform === 'none' ? '' : cs.transform,
      display: cs.display, visibility: cs.visibility, opacity: cs.opacity,
      overflow: cs.overflow,
      rect: rect(el),
    };
  };

  // 1. 缩放链条：从 html 一路到 #wrapper，看谁被 GBF 的 Size 缩了。
  const chainSel = ['html', 'body', '#mobage-game-container', '#gree-game-container',
                    '#wrapper', '#game', '#size', '#Size', '.character-illustrations',
                    '#_pageMypage', '#mypage'];
  const chain = {};
  for (const sel of chainSel) {
    const el = document.querySelector(sel);
    if (el) chain[sel] = describe(el);
  }

  // 2. 我们注入的那段样式（认 ._gpf-navL 这个特征串）。
  const ourSheets = [...document.querySelectorAll('style')]
    .filter(s => (s.textContent || '').includes('_gpf-navL'));
  const ourStyleText = ourSheets.map(s => s.textContent).join('\n');
  const ourRules = ourSheets.flatMap(s => [...(s.sheet ? s.sheet.cssRules : [])].map(r => ({
    selector: r.selectorText,
    css: r.cssText.slice(0, 160),
    hits: r.selectorText ? [...document.querySelectorAll(r.selectorText)].slice(0, 6).map(el => {
      const cs = getComputedStyle(el);
      return {tag: el.tagName.toLowerCase(), id: el.id || '',
              cls: (el.className || '').toString().slice(0, 60), display: cs.display,
              rect: rect(el)};
    }) : [],
  })));

  // 3. 立绘候选：页面里面积最大的可见图片。
  const imgs = [...document.images].map(img => ({img, r: img.getBoundingClientRect(), cs: getComputedStyle(img)}))
    .filter(o => o.r.width > 40 && o.r.height > 40 && o.cs.display !== 'none' && o.cs.visibility !== 'hidden' && o.cs.opacity !== '0');
  imgs.sort((a, b) => (b.r.width * b.r.height) - (a.r.width * a.r.height));
  const portrait = imgs[0] ? {desc: describe(imgs[0].img), src: (imgs[0].img.currentSrc || imgs[0].img.src || '').slice(0, 120)} : null;

  // 4. 入口候选：GBF 的入口图标多是带 click 的 div，不是 a/button，
  //    所以按 cursor:pointer 找才是准的。
  const seen = new Set();
  const clickables = [];
  const consider = (el) => {
    if (seen.has(el)) return;
    seen.add(el);
    const r = el.getBoundingClientRect();
    const cs = getComputedStyle(el);
    if (r.width < 20 || r.height < 20) return;
    if (cs.display === 'none' || cs.visibility === 'hidden' || cs.opacity === '0') return;
    clickables.push({el, r, cs});
  };
  for (const el of document.querySelectorAll('#wrapper *')) {
    if (getComputedStyle(el).cursor === 'pointer') consider(el);
  }
  for (const el of document.querySelectorAll('a, button, [role=button], [onclick]')) consider(el);
  clickables.sort((a, b) => (b.r.width * b.r.height) - (a.r.width * a.r.height));

  // 5. 叠放关系：按钮的中心点上，最上面是谁？立绘那一层是不是压在上面？
  // 立绘常常不是图片本身，而是它外面那个定位+层级的容器，所以往上找一层。
  let portraitLayer = imgs.length ? imgs[0].img : null;
  if (portraitLayer) {
    let el = portraitLayer.parentElement;
    while (el && el !== document.documentElement) {
      const cs = getComputedStyle(el);
      if (cs.position !== 'static' && (cs.zIndex !== 'auto' || cs.position === 'fixed')) {
        portraitLayer = el;
        break;
      }
      el = el.parentElement;
    }
  }
  const overlaps = [];
  if (portrait) {
    const pEl = portraitLayer;
    for (const o of clickables.slice(0, 40)) {
      const cx = o.r.x + o.r.width / 2, cy = o.r.y + o.r.height / 2;
      if (cx < 0 || cy < 0 || cx > innerWidth || cy > innerHeight) { o.offscreen = true; }
      const stack = document.elementsFromPoint(cx, cy);
      const top = stack[0];
      let coveredByPortrait = false;
      if (top) {
        coveredByPortrait = top === pEl || pEl.contains(top);
      }
      const hitIsClickableItself = top === o.el || o.el.contains(top) || (top && top.contains(o.el));
      overlaps.push({
        label: (o.el.textContent || '').trim().replace(/\s+/g, ' ').slice(0, 24),
        cls: (o.el.className || '').toString().slice(0, 50),
        href: (o.el.getAttribute && o.el.getAttribute('href') || '').slice(0, 60),
        rect: o.r ? {x: num(o.r.x), y: num(o.r.y), w: num(o.r.width), h: num(o.r.height)} : null,
        offscreen: !!o.offscreen,
        topmost: top ? describe(top) : null,
        stack: stack.slice(0, 4).map(el => describe(el)),
        hitSelf: hitIsClickableItself,
        coveredByPortrait,
      });
    }
  }

  // 6. 视口与内容尺寸（跟宿主日志里的口径对齐）。
  const inViewport = o => o.r.top >= 0 && o.r.bottom <= innerHeight &&
                          o.r.left >= 0 && o.r.right <= innerWidth;
  const summary = {
    clickables_total: clickables.length,
    clickables_in_viewport: clickables.filter(inViewport).length,
    clickables_below_fold: clickables.filter(o => o.r.top >= innerHeight).length,
    clickables_right_of_fold: clickables.filter(o => o.r.left >= innerWidth).length,
    covered_by_portrait: overlaps.filter(o => o.coveredByPortrait).length,
    hit_self: overlaps.filter(o => o.hitSelf).length,
    blocked_by_other: overlaps.filter(o => o.topmost && !o.hitSelf && !o.coveredByPortrait).length,
    doc_height: document.documentElement.scrollHeight,
  };
  const wrapper = document.querySelector('#wrapper');
  const container = document.querySelector('#mobage-game-container') || document.querySelector('#gree-game-container');
  const gameWidth = () => {
    if (!wrapper) return null;
    const wr = wrapper.getBoundingClientRect();
    const base = container ? container.getBoundingClientRect().left : 0;
    return num(wr.right - base + 1);
  };
  return {
    url: location.href,
    innerWidth: innerWidth, innerHeight: innerHeight, dpr: devicePixelRatio,
    scroll: {x: num(scrollX), y: num(scrollY)},
    injected: {
      autoCrop: window.__grancypherAutoCrop, hasFitGame: !!window.__grancypherFitGame,
      ourStyleCount: ourSheets.length, ourStyleText: ourStyleText.slice(0, 700),
    },
    measured: {content_css: gameWidth(),
               wrapper_left: wrapper ? num(wrapper.getBoundingClientRect().left) : null,
               container_left: container ? num(container.getBoundingClientRect().left) : null,
               body_scroll_w: document.body ? document.body.scrollWidth : null},
    chain, ourRules, summary,
    portrait,
    portraitLayer: portraitLayer ? describe(portraitLayer) : null,
    imageCount: imgs.length,
    images: imgs.slice(0, 6).map(o => ({...describe(o.img), src: (o.img.currentSrc || o.img.src || '').slice(0, 90)})),
    clickableCount: clickables.length,
    overlaps: overlaps.slice(0, 14),
  };
})()
"""


SIZE_JS = ("(() => {const w=document.querySelector('#wrapper'); if(!w) return 'none';"
           "const r=w.getBoundingClientRect();"
           "return Math.round(r.width)+'x'+Math.round(r.height)+'/'"
           "+document.querySelectorAll('#wrapper *').length;})()")


def evaluate(cdp: CDP, expression: str):
    try:
        result = cdp.send("Runtime.evaluate", {
            "expression": expression, "returnByValue": True})
    except (RuntimeError, OSError) as exc:
        return False, "{}: {}".format(type(exc).__name__, exc)
    if "exceptionDetails" in result:
        return False, json.dumps(result["exceptionDetails"], ensure_ascii=False)[:2000]
    return True, result.get("result", {}).get("value")


def open_page(port: int, timeout: float = 90.0) -> CDP:
    """连到 GBF 那个页面目标。

    页面目标会被导航换掉（Mobage 授权回跳），所以这里每次都重新列目标，
    并且取第一个匹配项——列表末尾往往是刚被销毁的辅助目标。
    """
    deadline = time.time() + timeout
    last_error = None
    while time.time() < deadline:
        try:
            targets = CDP.list_targets(port=port)
        except Exception as exc:
            last_error = exc
            time.sleep(1)
            continue
        pages = [t for t in targets
                 if t.get("type") == "page" and "granbluefantasy" in t.get("url", "")]
        for target in pages:
            try:
                cdp = CDP(target["webSocketDebuggerUrl"])
            except Exception as exc:
                last_error = exc
                continue
            ok, ready = evaluate(cdp, "!!document.querySelector('#wrapper')")
            if ok and ready:
                return cdp
            cdp.close()
            last_error = "页面里还没有 #wrapper（{} 个候选）".format(len(pages))
        time.sleep(2)
    raise RuntimeError("连不上 GBF 页面目标: {}".format(last_error))


def copy_quietly(src: Path, dst: Path) -> bool:
    try:
        dst.write_bytes(src.read_bytes())
        return True
    except OSError as exc:
        print("复制失败 {}: {}".format(src, exc))
        return False


def is_sharing_violation(src: Path) -> bool:
    """cookie 库到底是不是被独占着。

    CEF 的浏览器进程用「不给别人读」的共享模式打开 Cookies（其他库都是普通共享），
    所以只要真实实例还开着，连 CreateFile(GENERIC_READ) 都会拿到
    ERROR_SHARING_VIOLATION(32) —— 复制、只读连接、备份全都不成立，不是探针能绕的。
    """
    kernel32 = ctypes.windll.kernel32
    kernel32.CreateFileW.restype = ctypes.c_void_p
    kernel32.CreateFileW.argtypes = [ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32,
                                     ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32,
                                     ctypes.c_void_p]
    handle = kernel32.CreateFileW(str(src), 0x80000000, 7, None, 3, 0x80, None)
    if handle in (None, ctypes.c_void_p(-1).value):
        return kernel32.GetLastError() == 32
    kernel32.CloseHandle(handle)
    return False


def live_instances() -> list[str]:
    """谁正在占着真实配置（只报浏览器主进程，子进程太多没有意义）。"""
    try:
        result = subprocess.run(
            ["powershell", "-NoProfile", "-Command",
             "Get-CimInstance Win32_Process -Filter \"name='grancypher_qt.exe'\" "
             "| ForEach-Object { \"{0}|{1}\" -f $_.ProcessId, $_.CommandLine }"],
            capture_output=True, text=True, timeout=25)
    except (OSError, subprocess.SubprocessError) as exc:
        return ["查进程失败: {}".format(exc)]
    lines = []
    for line in (result.stdout or "").splitlines():
        pid, _, command = line.partition("|")
        # 带 --type= 的是 crashpad/network/renderer 之类的子进程，不持有配置。
        if command.strip() and "--type=" not in command:
            lines.append("{}: {}".format(pid.strip(), command.strip()))
    return lines


def snapshot_cookies(src: Path, dst: Path, wait_seconds: float = 10.0) -> int:
    """给真实 cookie 库拿一份一致性快照，拿不到时把原因说清楚。

    先试只读连接 + backup（这是唯一能保证「快照那一刻事务一致」的读法），失败再退
    成整文件复制。两条路都被独占挡住时不调 RuntimeError 里那种含糊话术，而是直接告
    诉用户关掉哪个进程再跑。
    """
    if not src.exists():
        raise RuntimeError("真实配置里没有 cookie 库：{}".format(src))
    deadline = time.time() + wait_seconds
    last_error = None
    while True:
        try:
            source = sqlite3.connect("{}?mode=ro".format(src.as_uri()), uri=True)
            target = sqlite3.connect(str(dst))
            try:
                source.backup(target)
                return target.execute(
                    "select count(*) from cookies where host_key like '%granblue%' "
                    "or host_key like '%mobage%' or host_key like '%gree%'").fetchone()[0]
            finally:
                source.close()
                target.close()
        except sqlite3.Error as exc:
            last_error = exc
            if not is_sharing_violation(src):
                break
            if time.time() >= deadline:
                holders = "\n  ".join(live_instances()) or "（没抓到主进程）"
                dst.unlink(missing_ok=True)
                raise RuntimeError(
                    "cookie 库被正在运行的实例独占，探针拿不到登录态。"
                    "先关掉下面这个进程（或改用别的取证方式）再跑：\n  {}".format(holders))
            time.sleep(1.0)
            continue
        break
    raise RuntimeError("读不到 cookie 库快照: {}".format(last_error))


def build_profile(work: Path, width: int) -> None:
    settings = json.loads((REAL_PROFILE / "settings.json").read_text(encoding="utf-8"))
    settings.update({
        "HomeUrl": "https://game.granbluefantasy.jp/#mypage",
        "AutoCropGameContentOnPageLoad": False,
        "WindowWidth": width,
        "WindowHeight": 852,
        "WindowX": 160,
        "WindowY": 40,
        "WindowMaximized": False,
        "ChromeExtensionsEnabled": False,
        # 系统代理此刻是关的（HKCU ProxyEnable=0），System 模式会直连超时，
        # 所以探针自己强制走手动代理。
        "ProxyMode": "Manual",
        "ManualProxy": "http://127.0.0.1:7890",
        "LocalCacheEnabled": True,
        # 缓存目录默认是所有配置共用的（真实实例正占着 D:\GBF Cache），必须挪走。
        "CacheDirectory": str(work / "Grancypher" / "Cache"),
        "CheckForUpdatesOnStartup": False,
        "RuntimeLogEnabled": True,
    })
    profile = work / "Grancypher" / "Profiles" / PROBE_PROFILE
    (profile / "Default" / "Network").mkdir(parents=True, exist_ok=True)
    (profile / "settings.json").write_text(json.dumps(settings), encoding="utf-8")
    src_local = REAL_PROFILE / "Local State"
    if src_local.exists():
        copy_quietly(src_local, profile / "Local State")
    src_cookies = REAL_PROFILE / "Default" / "Network" / "Cookies"
    dst_cookies = profile / "Default" / "Network" / "Cookies"
    counts = snapshot_cookies(src_cookies, dst_cookies)
    if not counts:
        raise RuntimeError("快照里没有 GBF/Mobage 的 cookie")
    print("cookie 快照 {} 条".format(counts))


def top_windows(pid: int) -> list[int]:
    user32 = ctypes.WinDLL("user32")
    callback = ctypes.WINFUNCTYPE(ctypes.wintypes.BOOL, ctypes.wintypes.HWND,
                                  ctypes.wintypes.LPARAM)
    user32.GetWindowThreadProcessId.argtypes = [ctypes.wintypes.HWND,
                                                ctypes.POINTER(ctypes.wintypes.DWORD)]
    user32.GetClassNameW.argtypes = [ctypes.wintypes.HWND, ctypes.wintypes.LPWSTR, ctypes.c_int]
    found = []

    @callback
    def visit(hwnd, _):
        owner = ctypes.wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid:
            name = ctypes.create_unicode_buffer(256)
            user32.GetClassNameW(hwnd, name, 256)
            if name.value.startswith("Qt"):
                found.append(hwnd)
        return True

    user32.EnumWindows.argtypes = [callback, ctypes.wintypes.LPARAM]
    user32.EnumWindows(visit, 0)
    return found


def set_width(hwnd: int, width_dip: int) -> None:
    user32 = ctypes.WinDLL("user32")
    user32.GetDpiForWindow.argtypes = [ctypes.wintypes.HWND]
    user32.GetDpiForWindow.restype = ctypes.wintypes.UINT
    scale = user32.GetDpiForWindow(hwnd) / 96.0
    rect = ctypes.wintypes.RECT()
    user32.GetWindowRect.argtypes = [ctypes.wintypes.HWND, ctypes.POINTER(ctypes.wintypes.RECT)]
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    height = rect.bottom - rect.top
    user32.SetWindowPos.argtypes = [ctypes.wintypes.HWND, ctypes.wintypes.HWND, ctypes.c_int,
                                    ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_uint]
    user32.SetWindowPos(hwnd, None, 0, 0, int(width_dip * scale), height,
                        0x0002 | 0x0004)  # NOMOVE | NOZORDER


def close(pid: int) -> None:
    user32 = ctypes.WinDLL("user32")
    user32.PostMessageW.argtypes = [ctypes.wintypes.HWND, ctypes.wintypes.UINT,
                                    ctypes.wintypes.WPARAM, ctypes.wintypes.LPARAM]
    for hwnd in top_windows(pid):
        user32.PostMessageW(hwnd, 0x0010, 0, 0)


def wait_port(log_path: Path, timeout=90) -> int:
    import re
    deadline = time.time() + timeout
    while time.time() < deadline:
        if log_path.exists():
            text = log_path.read_text(encoding="utf-8", errors="replace")
            match = re.search(r"调试端口:\s*(\d+)", text)
            if match:
                return int(match.group(1))
        time.sleep(0.3)
    raise TimeoutError("没读到调试端口")


def enable_dpi_awareness() -> None:
    """和外壳一致按物理像素算，否则 GetWindowRect 会被系统虚拟化。"""
    user32 = ctypes.WinDLL("user32")
    try:
        user32.SetProcessDpiAwarenessContext.argtypes = [ctypes.c_void_p]
        user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
    except (AttributeError, OSError):
        pass


def main() -> int:
    enable_dpi_awareness()
    work = Path(tempfile.mkdtemp(prefix="grancypher_mypage_layers_"))
    log_path = work / "grancypher_host.log"
    try:
        build_profile(work, 1448)
    except RuntimeError as exc:
        # 前置条件不满足（真实实例占着 cookie 库）要一眼看出来，别留一个空目录
        # 让人以为是探针跑挂了；退出码 3 表示「没测」，不是「测出问题」。
        print("SKIP: {}".format(exc))
        shutil.rmtree(work, ignore_errors=True)
        return 3
    env = dict(os.environ, LOCALAPPDATA=str(work))
    env.pop("GRANCYPHER_SETTINGS_PAGE", None)
    proc = subprocess.Popen([str(EXE), "--profile", PROBE_PROFILE], cwd=str(work), env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    report: dict = {"workdir": str(work), "pid": proc.pid}
    try:
        port = wait_port(log_path)
        report["port"] = port
        text = log_path.read_text(encoding="utf-8", errors="replace")
        report["fit_log_lines"] = [line for line in text.splitlines()
                                   if "游戏区适配" in line or "画布" in line][-12:]
        # 先等外壳报主框架加载成功，再连页面。
        deadline = time.time() + 150
        text = ""
        while time.time() < deadline:
            text = log_path.read_text(encoding="utf-8", errors="replace")
            if "主框架加载完成 status=200" in text:
                break
            time.sleep(1)
        if "主框架加载完成 status=200" not in text:
            report["log_tail"] = text.splitlines()[-25:]
            raise RuntimeError("主页没加载成功（多半是网络/代理），先别量渲染")

        def run(tag, expression):
            """每一步都重新连一次：GBF 授权回跳会把页面目标换掉。"""
            for _attempt in range(3):
                cdp = None
                try:
                    cdp = open_page(port, timeout=60)
                    ok, value = evaluate(cdp, expression)
                    if ok:
                        report[tag] = value
                        return value
                    report[tag + "_error"] = value
                except (OSError, RuntimeError) as exc:
                    report[tag + "_error"] = str(exc)
                finally:
                    if cdp is not None:
                        cdp.close()
                time.sleep(3)
            return None

        def shoot(tag):
            cdp = None
            try:
                cdp = open_page(port, timeout=60)
                shot = cdp.send("Page.captureScreenshot", {"format": "png"})
                png = SHOT_DIR / "mypage_{}.png".format(tag)
                png.write_bytes(base64.b64decode(shot["data"]))
                report[tag + "_shot"] = str(png)
            except (OSError, RuntimeError) as exc:
                report[tag + "_shot_error"] = str(exc)
            finally:
                if cdp is not None:
                    cdp.close()

        def measure(tag):
            run(tag, MEASURE_JS)
            shoot(tag)

        # 等 GBF 把主页画完：#wrapper 的尺寸和节点数连续四次不变。
        stable, previous = 0, None
        deadline = time.time() + 150
        while time.time() < deadline:
            size = run("wrapper_size", SIZE_JS)
            if size and size == previous:
                stable += 1
                if stable >= 3:
                    break
            else:
                stable = 0
            previous = size
            time.sleep(2)
        report["wrapper_ready"] = previous
        time.sleep(3)

        measure("wide_1448")
        # 主页画布有 2000+ 高，滚到底再拍一张，确认入口是不是在折叠线以下。
        run("scrolled_to", "(() => {scrollTo(0, 99999); return Math.round(scrollY);})()")
        time.sleep(2)
        shoot("wide_scrolled")
        run("scrolled_back", "(() => {scrollTo(0, 0); return Math.round(scrollY);})()")
        # 摘掉我们注入的样式，再量一次，看差异是不是我们造成的。
        run("removed_our_styles",
            "(() => {const s=[...document.querySelectorAll('style')]"
            ".filter(x=>(x.textContent||'').includes('_gpf-navL'));"
            "s.forEach(x=>x.remove()); return s.length;})()")
        time.sleep(3)
        measure("without_our_css")

        # 窄窗口（复现用户当前持久下来的 490）再量一次。
        windows = top_windows(proc.pid)
        report["windows"] = [hex(w) for w in windows]
        if windows:
            shell = max(windows, key=lambda h: (_rect(h)[2] - _rect(h)[0]) *
                                                (_rect(h)[3] - _rect(h)[1]))
            set_width(shell, 490)
            time.sleep(8)
            measure("narrow_490")
    finally:
        # 先落盘再收尾：关窗那一步出错不该把已经量到的数据一起丢掉。
        REPORT.write_text(json.dumps(report, ensure_ascii=False, indent=1), encoding="utf-8")
        print(json.dumps({"report": str(REPORT), "workdir": str(work),
                          "wide_ok": "wide_1448" in report,
                          "errors": {k: v for k, v in report.items()
                                     if k.endswith("_error")}}, ensure_ascii=False))
        try:
            close(proc.pid)
            proc.wait(timeout=30)
        except Exception as exc:
            print("关探针窗口失败: {}".format(exc))
    return 0


def _rect(hwnd: int):
    user32 = ctypes.WinDLL("user32")
    r = ctypes.wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    return (r.left, r.top, r.right, r.bottom)


if __name__ == "__main__":
    raise SystemExit(main())
