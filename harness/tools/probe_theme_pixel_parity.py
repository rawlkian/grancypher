"""「建窗就是这个主题」和「运行中点应用切到这个主题」的画面应当逐像素一致。

下拉框空心字属于「切完画面没跟上」这一大类，而这一类没法靠读控件内部缓存查完
（Ela 有几十个控件，每个自己决定换主题时刷不刷调色板）。所以直接比画面：同
一主题的两张截图，一张天生如此、一张切出来的，不一样就说明有控件的颜色没跟着
换。差异像素染红存成 parity-<档>-diff.png，肉眼定位是哪个控件。

参照组一次都不能切——实测只要经历过任意一次明暗切换就画坏，哪怕又切回原来那
档，跟着切的参照组等于拿坏画面比坏画面。

用法：
    python harness/tools/probe_theme_pixel_parity.py [--binary path]
产物：harness/out/parity-*.png
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness" / "tools"))
from probe_dual_pane_fit import (  # noqa: E402
    enable_dpi_awareness, main_window, wait_for)
from probe_material_refresh import GEOMETRY, apply_choice, rect, window_named  # noqa: E402
from probe_sidebar_bookmarks import capture_composed  # noqa: E402
from probe_combo_text_theme import elements, raise_window, u  # noqa: E402

OUT = ROOT / "harness" / "out"
STEP_DELTA = 24      # 单通道差这么多才算「像素不一样」；同状态重画不会差
TOLERANCE = 0.0005   # 允许 0.05%：一个控件的空心字就有几百像素，卡得住
def footer_mask(width, height):
    """页脚左下角那行状态提示（「设置已应用。」/「没有需要应用的改动。」）两边
    天生不是一句话，是文字内容不是颜色，量之前挖掉。"""
    return slice(height - 105, height), slice(0, int(width * 0.55))


def composed(hwnd, attempts=4):
    """WGC 偶发拿不到捕获项（窗口刚被切前台），重试几次。"""
    for attempt in range(attempts):
        try:
            return capture_composed(hwnd)
        except Exception as error:  # noqa: BLE001
            if attempt == attempts - 1:
                raise
            print(f"  note: 截图失败重试 {attempt + 1} ({str(error)[:80]})")
            time.sleep(0.8)
    raise AssertionError("unreachable")


def touched_rect(pid, settings):
    """「应用」按钮在截图内的矩形。

    探针点过的控件带着点击后的状态（悬停底色、焦点框），两组状态天生对不齐，
    这不是配色问题。只挖这一颗按钮，页脚其余部分照旧参与比对。
    """
    outer = rect(settings)
    for element in elements(pid, settings):
        if element["kind"] == "Button" and element["name"] == "应用":
            x = element["x"] - outer[0]
            y = element["y"] - outer[1]
            return (x, y, x + element["w"], y + element["h"])
    return None


def capture(binary, run, tag, theme, steps, name):
    """启动一个隔离实例，按 steps 切主题，截设置对话框。

    theme 是 settings.json 里的 ColorMode（Light / Dark），steps 里才是界面上的
    中文项——两个别混，喂错了会静默退回浅色，比对的就是两张不同主题的图。
    """
    profile = run / "Grancypher/Profiles" / tag
    profile.mkdir(parents=True, exist_ok=True)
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
    stderr = (run / f"stderr-{name}.log").open("w", encoding="utf-8")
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
        for choice, combo in steps:
            apply_choice(process.pid, settings, main, choice, combo)
            time.sleep(1.8)
        shots = []
        raise_window(settings)
        clicked = touched_rect(process.pid, settings)
        for _ in range(2):
            u.SetCursorPos(2, 2)
            time.sleep(0.45)
            shots.append(composed(settings))
        return shots, clicked
    finally:
        stderr.close()
        if process.poll() is not None:
            code = process.wait(timeout=25)
            if (code & 0xffffffff) != 0:
                print(f"  note: exit 0x{code & 0xffffffff:08x}")
        else:
            process.terminate()
            subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                           capture_output=True)


def diff_image(native, switched, name, extra=()):
    """两张图逐像素比对；返回 (差异比例, 最大差异块列表)。"""
    if native.size != switched.size:
        print(f"  !! 尺寸不一样 {native.size} vs {switched.size}")
        return None, []
    a = np.asarray(native, dtype=np.int16)
    b = np.asarray(switched, dtype=np.int16)
    delta = np.abs(a - b).max(axis=2)
    mask = delta > STEP_DELTA
    rows, cols = footer_mask(a.shape[1], a.shape[0])
    ignored = np.zeros_like(mask)
    ignored[rows, cols] = True
    for x0, y0, x1, y1 in extra:
        ignored[max(0, y0):y1, max(0, x0):x1] = True
    mask &= ~ignored
    ratio = float(mask.mean())
    overlay = np.asarray(switched).copy()
    overlay[mask] = (255, 0, 0)
    overlay[ignored] = (0, 128, 255)  # 挖掉的区域画成蓝，肉眼区分
    Image.fromarray(overlay).save(OUT / f"parity-{name}-diff.png")
    ys, xs = np.nonzero(mask)
    tiles: dict = {}
    for y, x in zip(ys.tolist(), xs.tolist()):
        key = (x // 40, y // 40)
        tiles[key] = tiles.get(key, 0) + 1
    top = sorted(tiles.items(), key=lambda kv: -kv[1])[:6]
    return ratio, top


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", type=Path,
                    default=ROOT / "harness/out/grancypher_qt.exe",
                    help="要测的外壳产物；默认是正式产物 grancypher_qt.exe")
    args = ap.parse_args()
    assert args.binary.exists(), "先构建 Qt 外壳：%s" % args.binary
    enable_dpi_awareness()
    failures = []

    def check(name, ok, detail):
        print(f"  {'PASS' if ok else 'FAIL'} {name}: {detail}")
        if not ok:
            failures.append(name)

    for theme, choice in (("dark", "深色"), ("light", "浅色")):
        tag = f"parity-{theme}"
        created = "Dark" if choice == "深色" else "Light"
        other_created = "Light" if created == "Dark" else "Dark"
        native_run = Path(tempfile.mkdtemp(prefix=f"grancypher_parity_{theme}_n_"))
        switch_run = Path(tempfile.mkdtemp(prefix=f"grancypher_parity_{theme}_s_"))
        print(f"== {theme}: 建窗 {created} 一次不切 / 从 {other_created} 切过来")
        native, native_clicked = capture(args.binary, native_run, tag, created,
                                         (), f"{theme}-native")
        switched, switched_clicked = capture(args.binary, switch_run, tag,
                                             other_created, ((choice, 0),),
                                             f"{theme}-switched")
        extra = tuple(r for r in (native_clicked, switched_clicked) if r)
        if not extra:
            print("  !! 没找到「应用」按钮，页脚状态差异会算成失败")
        for index, image in enumerate(native):
            image.save(OUT / f"parity-{theme}-native{index}.png")
        for index, image in enumerate(switched):
            image.save(OUT / f"parity-{theme}-switched{index}.png")
        self_ratio, _ = diff_image(native[0], native[1], f"{theme}-selfcheck",
                                   extra)
        check(f"{theme} 同状态重拍一致", self_ratio is not None
              and self_ratio < TOLERANCE,
              f"差异比例={round((self_ratio or 0) * 100, 3)}%")
        ratio, top = diff_image(native[0], switched[0], theme, extra)
        detail = f"差异比例={round((ratio or 0) * 100, 3)}%"
        if top:
            detail += " 差异块=" + " ".join(
                f"({tx * 40},{ty * 40})x{n}" for (tx, ty), n in top)
        check(f"{theme} 切出来和天生一样", ratio is not None
              and ratio < TOLERANCE, detail)
        if ratio is not None and ratio >= TOLERANCE:
            print(f"    差异图: {OUT / f'parity-{theme}-diff.png'}")
    print("\n产物目录:", OUT)
    if failures:
        print(f"FAIL: {len(failures)} 项 -> {failures}")
        return 1
    print("PASS: 切出来的画面和建窗就是该主题一致")
    return 0


if __name__ == "__main__":
    sys.exit(main())
