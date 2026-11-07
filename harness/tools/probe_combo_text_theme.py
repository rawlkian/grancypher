"""运行中切明暗后，设置页下拉框的文字颜色是否当场跟上（像素判定）。

盯的是用户报的那一条：浅色↔深色点完「应用」，下拉框里的字要重开设置窗口才
换过来。判据不看控件内部的缓存值，只看屏幕像素：

  文字反差 = 下拉框区域内「离底色最远的那批像素」和底色之间的亮度差。
  字色跟上新主题时反差接近满档（暗底亮字 / 亮底暗字）；停在旧主题时字几乎和
  底色同色，反差掉到几十以下。

用法：
    python harness/tools/probe_combo_text_theme.py [--binary path]
产物：harness/out/combo-text-*.png
"""
from __future__ import annotations

import argparse
import ctypes as c
import json
import os
from collections import Counter
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes as w

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness" / "tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, main_window, wait_for)
from probe_material_refresh import (  # noqa: E402
    GEOMETRY, apply_choice, luminance, rect, window_named)
from probe_sidebar_bookmarks import capture_composed  # noqa: E402

OUT = ROOT / "harness" / "out"
u = c.WinDLL("user32")
u.GetWindowRect.argtypes = [w.HWND, c.POINTER(w.RECT)]
u.SetForegroundWindow.argtypes = [w.HWND]
u.SetForegroundWindow.restype = w.BOOL
u.ShowWindow.argtypes = [w.HWND, c.c_int]


def raise_window(hwnd):
    """UIA 把没显示出来的对话框算成 offscreen，量之前先把它摆正。

    只动本探针自己启动的那进程里的窗口。
    """
    u.ShowWindow(hwnd, 5)  # SW_SHOW
    u.SetForegroundWindow(hwnd)
    time.sleep(0.7)


def redraw_all_children(hwnd):
    """整窗 + 所有子控件强制重画一遍（不改任何状态），用来分「颜色没跟上」
    和「颜色跟上了但那一次画坏」这两种情况。"""
    u.RedrawWindow.argtypes = [w.HWND, c.c_void_p, w.HANDLE, w.UINT]
    flags = 0x0001 | 0x0004 | 0x0100  # INVALIDATE | UPDATENOW | ALLCHILDREN
    assert u.RedrawWindow(hwnd, None, None, flags)
    time.sleep(0.8)


def elements(pid, settings):
    script = str(ROOT / "harness/tools/probe_combo_rects.ps1")
    result = subprocess.run(
        ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
         "-File", script, "-SettingsHwnd", str(settings), "-AppPid", str(pid)],
        capture_output=True, text=True, encoding="utf-8", errors="replace",
        creationflags=subprocess.CREATE_NO_WINDOW)
    if result.returncode != 0:
        raise RuntimeError((result.stderr or result.stdout)[-300:])
    found = []
    for line in (result.stdout or "").splitlines():
        match = re.match(r"ELEMENT kind=(\w+) index=(\d+) offscreen=(\d+) "
                         r"rect=(-?\d+),(-?\d+)x(\d+)x(\d+)(?: (.*))?$", line)
        if not match:
            continue
        kind, _index, off, x, y, width, height, name = match.groups()
        found.append({"kind": kind, "offscreen": int(off), "x": int(x),
                      "y": int(y), "w": int(width), "h": int(height),
                      "name": (name or "").strip().removeprefix("name=")})
    return found


def text_contrast(image, box, tag, label, save=True):
    """下拉框区域内的文字反差：离主色最远的那批像素 vs 主色。"""
    x, y, bw, bh = box
    crop = image.crop((max(0, x), max(0, y), min(image.width, x + bw),
                       min(image.height, y + bh)))
    if crop.width < 20 or crop.height < 10:
        print(f"    !! {label} 区域太小 {crop.size}")
        return None
    if save:
        crop.save(OUT / f"combo-text-{tag}-{label}.png")
    counter = Counter(crop.getdata())
    base = counter.most_common(1)[0][0]
    ranked = sorted(counter.items(),
                    key=lambda kv: -abs(luminance(kv[0]) - luminance(base)))
    far, _ = ranked[0]
    # 单像素可能是抗锯齿边缘/桌面杂色，取反差最大的前 1% 像素的平均色。
    total = sum(n for _, n in ranked)
    picked, taken = [], 0
    for color, n in ranked:
        picked.extend([color] * n)
        taken += n
        if taken >= max(4, total // 100):
            break
    avg = tuple(round(sum(p[i] for p in picked) / len(picked))
                for i in range(3))
    gap = abs(luminance(avg) - luminance(base))
    print(f"    {label} 底色={base} 字色≈{avg} 最远={far} 反差={round(gap)} "
          f"字形像素={len(picked)}")
    return {"base": base, "text": avg, "contrast": gap}


def measure(pid, settings, tag):
    visible = []
    for _ in range(10):
        raise_window(settings)
        visible = [e for e in elements(pid, settings)
                   if not e["offscreen"] and e["w"] > 40 and e["h"] > 12]
        if any(e["kind"] == "ComboBox" for e in visible):
            break
    image = capture_composed(settings)
    outer = rect(settings)
    combos = [e for e in visible if e["kind"] == "ComboBox"]
    print(f"  {tag}: 图像={image.size} 下拉={len(combos)} 个，"
          f"另量 {len(visible) - len(combos)} 处文字/按钮")
    out = {}
    for index, combo in enumerate(combos):
        label = f"combo{index}"
        box = (combo["x"] - outer[0] + 6, combo["y"] - outer[1] + 4,
               combo["w"] - 44, combo["h"] - 8)
        out[index] = text_contrast(image, box, tag, label)
    extras = [e for e in visible
              if e["kind"] != "ComboBox" and e["name"]][:6]
    for extra in extras:
        box = (extra["x"] - outer[0] + 2, extra["y"] - outer[1] + 2,
               extra["w"] - 4, extra["h"] - 4)
        text_contrast(image, box, tag,
                      f"{extra['kind'].lower()}-"
                      f"{re.sub(r'[^0-9A-Za-z一-鿿]', '', extra['name'])[:10]}",
                      save=False)
    return out


def run_case(binary, run, port, tag, theme, steps=()):
    profile = run / "Grancypher/Profiles" / tag
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps(dict({
        "HomeUrl": "about:blank",
        "ProxyMode": "System",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "WindowOpacity": 1.0,
        "ColorMode": theme,
        "SurfaceMode": "Solid",
        "BookmarkBarMode": "Top",
    }, **GEOMETRY)), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run),
               GRANCYPHER_SETTINGS_PAGE="外观")
    stderr = (run / f"stderr-{tag}.log").open("w", encoding="utf-8")
    process = subprocess.Popen([str(binary), "--profile", tag], cwd=run,
                               env=env, stdout=stderr, stderr=stderr,
                               creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        def alive():
            if process.poll() is not None:
                raise RuntimeError(
                    f"host exited 0x{process.returncode & 0xffffffff:08x}")
            return main_window(process.pid)
        main = wait_for(alive)
        settings = wait_for(lambda: window_named(process.pid, "设置"))
        time.sleep(2.0)
        print(f"== {tag}: 建窗 {theme}")
        got = {"before": measure(process.pid, settings, f"{tag}-before")}
        for choice, combo in steps:
            apply_choice(process.pid, settings, main, choice, combo)
            time.sleep(1.8)
            got[f"after-{choice}"] = measure(
                process.pid, settings, f"{tag}-after-{choice}")
            redraw_all_children(settings)
            got[f"after-{choice}-refreshed"] = measure(
                process.pid, settings, f"{tag}-after-{choice}-refreshed")
        close_window(process.pid)
        code = process.wait(timeout=25)
        if (code & 0xffffffff) != 0:
            print(f"  note: exit 0x{code & 0xffffffff:08x}")
        return got
    finally:
        stderr.close()
        if process.poll() is None:
            process.terminate()
            subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                           capture_output=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", type=Path,
                    default=ROOT / "harness/out/grancypher_qt.exe",
                    help="要测的外壳产物；默认是正式产物 grancypher_qt.exe")
    args = ap.parse_args()
    assert args.binary.exists(), "先构建 Qt 外壳：%s" % args.binary
    enable_dpi_awareness()
    run = Path(tempfile.mkdtemp(prefix="grancypher_combo_text_"))
    light = run_case(args.binary, run, 0, "ct-light", "Light")
    dark = run_case(args.binary, run, 0, "ct-dark", "Dark")
    # 基准：建窗就是该主题时下拉框的文字反差。
    base_light = {i: v["contrast"] for i, v in light["before"].items() if v}
    base_dark = {i: v["contrast"] for i, v in dark["before"].items() if v}
    if not base_light or not base_dark:
        print("FAIL: 基准没量到下拉框，判定跳过")
        return 1
    # 切换：浅色建窗 → 应用深色；深色建窗 → 应用浅色。
    switched = run_case(args.binary, run, 0, "ct-l2d", "Light",
                        steps=(("深色", 0),))
    back = run_case(args.binary, run, 0, "ct-d2l", "Dark",
                    steps=(("浅色", 0),))
    print("\n== 判定 ==")
    failures = []

    def check(name, ok, detail):
        print(f"  {'PASS' if ok else 'FAIL'} {name}: {detail}")
        if not ok:
            failures.append(name)

    def judge(label, case, expect, key):
        for index, got in case[key].items():
            if not got:
                continue
            want = base_dark.get(index) if expect == "dark" else base_light.get(
                index)
            check(f"{label} {key} combo{index} 字色跟上",
                  got["contrast"] >= max(60, want * 0.6),
                  f"反差={round(got['contrast'])} 基准={round(want)} "
                  f"底色={got['base']} 字色={got['text']}")

    for name, case, expect in (("浅→深", switched, "dark"),
                               ("深→浅", back, "light")):
        key = [k for k in case if k.startswith("after-") and
               not k.endswith("-refreshed")][0]
        judge(name, case, expect, key)
        judge(f"{name}(强制重画后)", case, expect, key + "-refreshed")
    print("\n产物目录:", OUT, "\nrun:", run)
    if failures:
        print(f"FAIL: {len(failures)} 项 -> {failures}")
        return 1
    print("PASS: 下拉框文字随主题当场刷新")
    return 0


if __name__ == "__main__":
    sys.exit(main())
