"""材质/明暗在运行中改完，外壳表面是否当场正确（像素判定，不看读回值）。

盯的是三件被量出来的事：
  1. 纯色深色下书签栏和标题栏必须是同一块表面，不能是没画过的 (0,0,0)；
  2. 深色主题的材质表面必须是暗的——DWM 只在建立 backdrop 那一次读属性
     38/20，运行中只改属性的话读回是新值、画的还是旧的那块浅色；
  3. 点「应用」后主窗口和设置窗口都要立刻跟着换，不用关掉设置重开。

做法：先按「建窗时就是这样」量一份基准，再用真实设置页下拉 + 应用按钮切过去，
要求两者一致。所有用例同一份几何，材质颜色吃桌面壁纸，所以位置固定才可比。
截图用 Windows Graphics Capture（按 HWND 取帧，别的程序盖在上面不影响）。

用法：
    python harness/tools/probe_material_refresh.py [--binary path]
    python harness/tools/probe_material_refresh.py --cases ref,switch-solid
产物：harness/out/material-refresh-*.png
"""
from __future__ import annotations

import argparse
import ctypes as c
from ctypes import wintypes as w
from collections import Counter
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness" / "tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, find_top_windows, main_window,
    wait_for)
from probe_sidebar_bookmarks import capture_composed  # noqa: E402

OUT = ROOT / "harness" / "out"
u = c.WinDLL("user32")
dwm = c.WinDLL("dwmapi")
u.GetWindowTextW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
u.IsWindowVisible.argtypes = [w.HWND]
u.GetWindowRect.argtypes = [w.HWND, c.POINTER(w.RECT)]
dwm.DwmGetWindowAttribute.argtypes = [w.HWND, w.DWORD, c.c_void_p, w.DWORD]
u.GetWindowLongW.argtypes = [w.HWND, c.c_int]
u.GetWindowLongW.restype = w.DWORD
u.ShowWindow.argtypes = [w.HWND, c.c_int]
u.ShowWindow.restype = w.BOOL
DWM_NAME = {1: "Solid", 2: "Mica", 3: "Acrylic", 4: "MicaAlt"}
GEOMETRY = {"WindowX": 120, "WindowY": 90, "WindowWidth": 980,
            "WindowHeight": 660}


def backdrop(hwnd) -> int:
    v = c.c_int(-1)
    assert dwm.DwmGetWindowAttribute(hwnd, 38, c.byref(v), 4) == 0
    return v.value


def title(hwnd) -> str:
    buf = c.create_unicode_buffer(256)
    u.GetWindowTextW(hwnd, buf, 256)
    return buf.value


def window_named(pid, name):
    for hwnd in find_top_windows(pid):
        if title(hwnd) == name and u.IsWindowVisible(hwnd):
            return hwnd
    return None


def rect(hwnd):
    r = w.RECT()
    u.GetWindowRect(hwnd, c.byref(r))
    return (r.left, r.top, r.right, r.bottom)


class MonitorInfo(c.Structure):
    _fields_ = [("cb", w.DWORD), ("rcMonitor", w.RECT),
                ("rcWork", w.RECT), ("dwFlags", w.DWORD)]


def work_area(hwnd):
    u.MonitorFromWindow.argtypes = [w.HWND, w.DWORD]
    u.MonitorFromWindow.restype = w.HANDLE
    u.GetMonitorInfoW.argtypes = [w.HANDLE, c.POINTER(MonitorInfo)]
    u.GetMonitorInfoW.restype = w.BOOL
    info = MonitorInfo()
    info.cb = c.sizeof(info)
    assert u.GetMonitorInfoW(u.MonitorFromWindow(hwnd, 2), c.byref(info))
    r = info.rcWork
    return (r.left, r.top, r.right, r.bottom)


def row_colour(image, y, x0, x1):
    counter = Counter()
    for x in range(x0, min(x1, image.width)):
        counter[image.getpixel((x, y))] += 1
    return counter.most_common(1)[0] if counter else ((0, 0, 0), 0)


def page_top(image, fixture):
    """网页视口的第一行：夹具页底色连续出现的位置。

    书签栏（Top 模式）紧贴视口上方，所以「视口上面那段」就是要检的条带；
    固定 y 区间会串到标题栏里去，量出来是两行的平均色，骗过判定。
    """
    x0, x1 = image.width // 3, image.width * 2 // 3
    run = 0
    for y in range(4, min(400, image.height)):
        if distance(row_colour(image, y, x0, x1)[0], fixture) <= 8:
            run += 1
            if run >= 24:
                return y - run + 1
        else:
            run = 0
    return None


def bands(image, fixture=(40, 83, 107)):
    """外壳表面的几块：标题栏 / 视口上方条带 / 竖栏 / 视口上方的全黑行。"""
    out = {}
    top = page_top(image, fixture)
    x0, x1 = image.width // 3, image.width * 2 // 3
    out["标题栏"] = row_colour(image, 24, x0, x1)[0]
    # Sample the rail margin, avoiding the accent-coloured buttons at y=300.
    rail = Counter(image.getpixel((image.width - 5, y))
                   for y in range(80, max(81, image.height - 80)))
    out["竖栏"] = rail.most_common(1)[0][0]
    if top is None:
        out["视口顶"] = None
        out["书签栏"] = None
        out["全黑行"] = None
        return out
    out["视口顶"] = top
    strip = range(max(4, top - 36), max(5, top - 6))
    counter = Counter()
    for y in strip:
        for x in range(x0, x1):
            counter[image.getpixel((x, y))] += 1
    out["书签栏"] = counter.most_common(1)[0][0] if counter else None
    black = 0
    # 整扇窗口都扫：上面那块条带修好了，不代表底部条带 / 悬浮栏没漏画。
    for y in range(4, image.height - 4):
        color, count = row_colour(image, y, 6, image.width - 6)
        if sum(color) < 12 and count > (image.width - 12) * 0.6:
            black += 1
    out["全黑行"] = black
    return out


def distance(a, b):
    if a is None or b is None:
        return 999
    return max(abs(x - y) for x, y in zip(a, b))


def luminance(color):
    """深浅档：材质表面绝对色吃窗口背后的内容，档不能。"""
    if color is None:
        return -1
    return 0.2126 * color[0] + 0.7152 * color[1] + 0.0722 * color[2]


def shoot(hwnd, tag):
    for attempt in range(4):
        try:
            image = capture_composed(hwnd)
            break
        except Exception as error:  # noqa: BLE001
            if attempt == 3:
                raise
            print(f"    截图重试: {error}")
            time.sleep(1.2)
    path = OUT / f"material-refresh-{tag}.png"
    image.save(path)
    got = bands(image)
    got["材质读回"] = DWM_NAME.get(backdrop(hwnd), "?")
    print(f"  {tag}: rect={rect(hwnd)} backdrop="
          f"{backdrop(hwnd)}({got['材质读回']})")
    for label, color in got.items():
        print(f"    {label}: {color}")
    return got


def apply_choice(pid, settings, main, choice, combo):
    script = str(ROOT / "harness/tools/probe_appearance_choice.ps1")
    result = subprocess.run(
        [shutil.which("pwsh") or "powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
         "-File", script, "-SettingsHwnd", str(settings),
         "-MainHwnd", str(main), "-AppPid", str(pid), "-Choice", choice,
         "-ComboIndex", str(combo)],
        capture_output=True, text=True, encoding="utf-8", errors="replace")
    line = (result.stdout or "").strip() or (result.stderr or "").strip()
    print(f"  {line[:220]}")
    if result.returncode != 0:
        raise RuntimeError(f"settings apply failed: {line[-300:]}")


def dump_windows(pid):
    for hwnd in find_top_windows(pid):
        r = rect(hwnd)
        print(f"    hwnd={hwnd:#x} visible={bool(u.IsWindowVisible(hwnd))} "
              f"rect={r} title={title(hwnd)!r}")


def run_case(binary, run, port, tag, theme, start_material, steps=(),
             bar="Top"):
    profile = run / "Grancypher/Profiles" / tag
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps(dict({
        "HomeUrl": f"http://127.0.0.1:{port}/",
        "ProxyMode": "System",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "WindowOpacity": 1.0,
        "ColorMode": theme,
        "SurfaceMode": start_material,
        "BookmarkBarMode": bar,
    }, **GEOMETRY)), encoding="utf-8")
    (profile / "bookmarks.json").write_text(json.dumps([
        {"Id": "b1", "ParentId": None, "IsFolder": False,
         "ShowInSidebar": True, "IconSource": "", "IconText": "测",
         "IconColor": "#3B6EA5", "Title": "表面核对",
         "Url": f"http://127.0.0.1:{port}/"},
    ]), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run),
               GRANCYPHER_SETTINGS_PAGE="外观")
    env.pop("GRANCYPHER_BACKDROP_PROBE", None)
    log = run / "grancypher_host.log"
    if log.exists():
        log.unlink()
    stderr = (run / f"stderr-{tag}.log").open("w", encoding="utf-8")
    process = subprocess.Popen([str(binary), "--profile", tag], cwd=run,
                               env=env, stdout=stderr, stderr=stderr,
                               creationflags=subprocess.CREATE_NO_WINDOW)

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") \
            if log.exists() else ""

    try:
        wait_for(lambda: "主框架加载完成" in text())
        main = wait_for(lambda: main_window(process.pid))
        try:
            settings = wait_for(lambda: window_named(process.pid, "设置"))
        except TimeoutError:
            print("  设置窗口没等到，本进程顶层窗口：")
            dump_windows(process.pid)
            raise
        time.sleep(1.8)
        print(f"== {tag}: 建窗 {start_material}/{theme}")
        got = {"before-main": shoot(main, f"{tag}-before-main"),
               "before-settings": shoot(settings, f"{tag}-before-settings")}
        geometry_before = rect(main)
        for choice, combo in steps:
            apply_choice(process.pid, settings, main, choice, combo)
            time.sleep(1.6)
            got[f"after-{choice}"] = shoot(main, f"{tag}-after-{choice}")
            got[f"after-{choice}-settings"] = shoot(
                settings, f"{tag}-after-{choice}-settings")
        if geometry_before != rect(main):
            print(f"  !! 切换后窗口矩形变了: {geometry_before} -> "
                  f"{rect(main)}")
        # 重建背景靠「加上 WS_CAPTION 再摘掉」；量完颜色后确认样式位摘干净，
        # 并且最大化仍然只占工作区（Ela 的 NCCALCSIZE / clamp 依赖这个样式位）。
        style_left = bool(u.GetWindowLongW(main, -16) & 0x00C00000)
        maximized = None
        if steps:
            u.ShowWindow(main, 3)  # SW_MAXIMIZE
            time.sleep(1.4)
            maximized = rect(main)
            u.ShowWindow(main, 9)  # SW_RESTORE
            time.sleep(0.6)
            restored = rect(main)
            if restored != geometry_before:
                print(f"  !! 还原后几何不对: {geometry_before} -> {restored}")
        work = work_area(main)
        print(f"  样式/几何：残留 WS_CAPTION={style_left} "
              f"最大化={maximized} 工作区={work}")
        rebuild = sum(1 for line in text().splitlines()
                      if "[material]" in line and "rebuild=1" in line)
        no_rebuild = sum(1 for line in text().splitlines()
                         if "[material]" in line and "rebuild=0" in line)
        print(f"  日志：rebuild=1 共 {rebuild} 行，rebuild=0 共 {no_rebuild} 行")
        close_window(process.pid)
        code = process.wait(timeout=25)
        # 退出阶段 0xc0000005 在旧构建上同样复现（关掉窗口之后崩），
        # 和表面/材质无关，这里只记录，不当成本次检查的失败。
        if (code & 0xffffffff) != 0:
            print(f"  note: exit 0x{code & 0xffffffff:08x}"
                  "（退出阶段崩溃，旧构建同样复现）")
        return {"tag": tag, "bands": got, "rebuild": rebuild,
                "no_rebuild": no_rebuild, "style_left": style_left,
                "maximized": maximized, "work": work}
    finally:
        stderr.close()
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(process.pid), "/T",
                                "/F"], capture_output=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", type=Path,
                    default=ROOT / "harness/out/grancypher_qt.exe",
                    help="要测的外壳产物；默认是正式产物 grancypher_qt.exe")
    ap.add_argument("--cases", default="",
                    help="逗号分隔的用例名前缀；空=全部")
    args = ap.parse_args()
    assert args.binary.exists(), "先构建 Qt 外壳：%s" % args.binary
    enable_dpi_awareness()

    class Fixture(BaseHTTPRequestHandler):
        def do_GET(self):
            body = (b"<!doctype html><meta charset='utf-8'>"
                    b"<body style='margin:0;background:#28536b;height:100%'>")
            self.send_response(200)
            self.send_header("Content-Type", "text/html;charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *_):
            pass

    server = ThreadingHTTPServer(("127.0.0.1", 0), Fixture)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    run = Path(tempfile.mkdtemp(prefix="grancypher_verify_surface_"))
    cases = {}
    try:
        all_cases = (
                ("ref-solid-dark", "Dark", "Solid", (), None, "Top"),
                ("ref-solid-light", "Light", "Solid", (), None, "Top"),
                ("ref-solid-dark-bottombar", "Dark", "Solid", (), None,
                 "Bottom"),
                ("ref-solid-dark-floatingbar", "Dark", "Solid", (), None,
                 "Floating"),
                ("ref-mica-dark", "Dark", "Mica", (), None, "Top"),
                ("ref-mica-light", "Light", "Mica", (), None, "Top"),
                ("ref-acrylic-dark", "Dark", "Acrylic", (), None, "Top"),
                ("ref-micaalt-dark", "Dark", "MicaAlt", (), None, "Top"),
                ("switch-solid-to-mica-dark", "Dark", "Solid",
                 (("Mica", 1),), "ref-mica-dark", "Top"),
                ("switch-solid-to-acrylic-dark", "Dark", "Solid",
                 (("亚克力", 1),), "ref-acrylic-dark", "Top"),
                ("switch-solid-to-micaalt-dark", "Dark", "Solid",
                 (("Mica Alt", 1),), "ref-micaalt-dark", "Top"),
                ("switch-mica-dark-to-light", "Dark", "Mica",
                 (("浅色", 0),), "ref-mica-light", "Top"),
                ("switch-mica-to-solid-dark", "Dark", "Mica",
                 (("Skybound", 1),), "ref-solid-dark", "Top"),
        )
        wanted = [x for x in args.cases.split(",") if x]
        for tag, theme, material, steps, ref, bar in all_cases:
            if wanted and not any(tag.startswith(x) for x in wanted):
                continue
            record = run_case(args.binary, run, server.server_port, tag,
                              theme, material, steps, bar)
            record["ref"] = ref
            cases[tag] = record
        if wanted and len(cases) != len(all_cases):
            print("\n只跑了指定用例，跳过判定。产物目录:", OUT)
            return 0
    finally:
        server.shutdown()

    print("\n== 判定 ==")
    failures = []

    def check(name, ok, detail):
        print(f"  {'PASS' if ok else 'FAIL'} {name}: {detail}")
        if not ok:
            failures.append(name)

    def last_main_bands(tag):
        bands_map = cases[tag]["bands"]
        keys = [k for k in bands_map
                if k.startswith("after-") and not k.endswith("-settings")]
        return bands_map[keys[-1]] if keys else bands_map["before-main"]

    def last_settings_bands(tag):
        bands_map = cases[tag]["bands"]
        keys = [k for k in bands_map if k.endswith("-settings")]
        return bands_map[keys[-1]]

    LABELS = ("标题栏", "书签栏", "竖栏")
    STUCK_LIGHT = (243, 243, 243)
    switch_tags = [t for t, _, _, _, r, _b in all_cases if r]

    # 1) 外壳条带不能是没画过的 backing store（纯黑），纯色模式下还要和
    #    标题栏共用同一块表面。
    for tag, record in cases.items():
        for shot, got in record["bands"].items():
            if not shot.endswith("-main"):
                continue
            check(f"{tag}/{shot} 视口上方没有全黑行",
                  got.get("视口顶") is not None and got["全黑行"] == 0,
                  f"视口顶={got.get('视口顶')} 全黑行数={got.get('全黑行')}")
            if got["材质读回"] == "Solid":
                gap = distance(got["书签栏"], got["标题栏"])
                check(f"{tag}/{shot} 纯色下书签栏与标题栏同一块表面",
                      gap <= 8, f"书签栏={got['书签栏']} 标题栏={got['标题栏']} "
                                f"差={gap}")

    # 2) 三种系统材质都必须和纯色明显不同（否则「挂上材质」只是读回值对）。
    solid = {theme.lower(): cases[f"ref-solid-{theme.lower()}"]
             ["bands"]["before-main"] for theme in ("Dark", "Light")}
    for ref in ("ref-mica-dark", "ref-acrylic-dark", "ref-micaalt-dark"):
        base = cases[ref]["bands"]["before-main"]
        for label in LABELS:
            gap = distance(base[label], solid["dark"][label])
            check(f"{ref} {label} 明显不同于纯色", gap > 12,
                  f"纯色={solid['dark'][label]} 材质={base[label]} 差={gap}")

    # 3) 运行中点「应用」后的样子 = 建窗时就是这样。
    for tag in switch_tags:
        got = last_main_bands(tag)
        ref = cases[tag]["ref"]
        base = cases[ref]["bands"]["before-main"]
        for label in LABELS:
            gap = distance(got[label], base[label])
            check(f"{tag} {label} 与 {ref} 一致", gap <= 10,
                  f"实测={got[label]} 基准={base[label]} 差={gap}")
            if ref.endswith("-dark"):
                stuck = distance(got[label], STUCK_LIGHT)
                check(f"{tag} {label} 不是卡住的浅色材质", stuck > 40,
                      f"实测={got[label]} 与 {STUCK_LIGHT} 差={stuck}")
        check(f"{tag} 材质读回与基准一致",
              got["材质读回"] == base["材质读回"],
              f"实测={got['材质读回']} 基准={base['材质读回']}")
        dialog = last_settings_bands(tag)
        before_dialog = cases[tag]["bands"]["before-settings"]
        # 材质表面的绝对色吃「窗口背后此刻是什么」：设置窗口压在桌面上，主窗口压
        # 在别的地方，同一时刻两扇的绝对色本来就能差几十（亚克力深色量到过
        # (130,131,131)，重跑又是 (82,83,83)）。所以不比两扇同档，改和「同一扇、
        # 同一个位置、切换前」比——背景没变，差的就是材质；停在旧表面正是用户报
        # 的那条。色差照旧打出来给人看。
        moved = distance(dialog["标题栏"], before_dialog["标题栏"])
        gap = distance(dialog["标题栏"], got["标题栏"])
        check(f"{tag} 设置窗口跟着换材质",
              dialog["材质读回"] == got["材质读回"] and moved > 12,
              f"主={got['标题栏']}/{got['材质读回']} "
              f"设置={dialog['标题栏']}/{dialog['材质读回']} "
              f"切换前={before_dialog['标题栏']} 变化={moved} 色差={gap}")
        check(f"{tag} 重建后没留原生标题栏样式位",
              not cases[tag]["style_left"],
              f"残留 WS_CAPTION={cases[tag]['style_left']}")
        maximized, work = cases[tag]["maximized"], cases[tag]["work"]
        inside = (maximized is not None and work is not None
                  and maximized[1] >= work[1] - 1
                  and maximized[3] <= work[3] + 1
                  and maximized[0] >= work[0] - 1
                  and maximized[2] <= work[2] + 1)
        check(f"{tag} 重建后最大化仍只占工作区", inside,
              f"最大化={maximized} 工作区={work}")

    # 4) 重建只在需要的时机发生：建窗时不需要（材质本来就挂对了，白白闪一下
    #    边框），改材质时需要。切**回**纯色同样需要：DWM 只在建立 backdrop 时
    #    读属性 38，光把边距归零、类型写成 None 停不掉已经在跑的磨砂——低占用
    #    模式要的正是让它停下来。
    for tag in [t for t, _, _, _, r, _b in all_cases if not r]:
        check(f"{tag} 首帧不多余重建", cases[tag]["rebuild"] == 0,
              f"rebuild=1 行数={cases[tag]['rebuild']}")
    for tag in switch_tags:
        to_solid = cases[tag]["ref"] == "ref-solid-dark"
        check(f"{tag} {'切回纯色也停了 backdrop' if to_solid else '切到材质时重建了 DWM 背景'}",
              cases[tag]["rebuild"] >= 1,
              f"rebuild=1 行数={cases[tag]['rebuild']}")

    print("\n产物目录:", OUT)
    print("run:", run)
    if failures:
        print(f"FAIL: {len(failures)} 项不通过 -> {failures}")
        return 1
    print("PASS: 书签栏同色 / 材质深色正确 / 应用即刷新")
    return 0


if __name__ == "__main__":
    sys.exit(main())
