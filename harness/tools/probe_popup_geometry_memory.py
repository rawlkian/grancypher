"""验弹窗的几何记忆：开 → 拖到别处 → 关 → 再开，第二次要落在第一次拖好的大小和位置上。

太郎的「开启窗口栏」是 `chrome.windows.create({url:'src/views/popup/main.html
?WindowPanel<tabId>', width:360, height:800})`。外壳按「扩展 id + 页面路径 + 面板名」
记几何，tabId 每次变、不算新窗口。存的单位是 Qt 的 DIP，和 settings.json 里
TarouWindowSizes 的 Width/Height/X/Y 对应。

对着**正在运行**的外壳跑，前提是这个 profile 里装了太郎并且有一个游戏页面开着。

用法：
    python harness/tools/probe_popup_geometry_memory.py --pid 6168
"""

from __future__ import annotations

import argparse
import ctypes
import json
import os
from pathlib import Path
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness" / "tools"))

from cdp import CDP  # noqa: E402
from probe_popup_size import children, rect, scale, top_windows, window_class  # noqa: E402
from probe_window_panel_crash import (  # noqa: E402
    CREATE_WINDOW,
    TAROU_ID,
    attach_sw,
    evaluate,
    host_port,
    log_offset,
    new_log,
    pid_alive,
)

user32 = ctypes.windll.user32
WM_CLOSE = 0x0010
SWP_NOZORDER = 0x0004
SWP_NOACTIVATE = 0x0010

# 模拟用户拖出来的几何（DIP）：和扩展请求的 360x800 差得足够远，好认。
MOVED = {"x": 200, "y": 150, "width": 500, "height": 700}


def popup_handles(pid: int):
    """pid 下面那些**外壳自己的**弹窗顶层窗口句柄。

    只认 Qt 的顶层窗口：内核为 `chrome.windows.create` 临时建的那层
    Chrome_WidgetWin_1 在接管完就被销毁了，量到它只会拿到 scale=0。
    """
    out = set()
    for hwnd in top_windows(pid):
        if not window_class(hwnd).startswith("Qt"):
            continue
        if any(window_class(k) == "Chrome_WidgetWin_1" for k in children(hwnd)):
            out.add(hwnd)
    return out


def wait_new_handle(pid: int, before, timeout=15.0):
    """等一个**留下来的**新弹窗：连续三轮还在才算，接管过程会瞬掉几个句柄。"""
    deadline = time.monotonic() + timeout
    streak = {}
    while time.monotonic() < deadline:
        current = popup_handles(pid) - before
        for hwnd in current:
            streak[hwnd] = streak.get(hwnd, 0) + 1
            if streak[hwnd] >= 3:
                return hwnd
        for gone in [h for h in streak if h not in current]:
            streak.pop(gone)
        time.sleep(0.25)
    return None


def dip_rect(hwnd):
    ratio = scale(hwnd)
    if ratio <= 0:
        raise SystemExit(
            "hwnd=0x{:08x} 的 DPI 拿不到（{!r}）——多半量到了临时窗口，不是外壳的弹窗".format(
                hwnd, window_class(hwnd)))
    l, t, w, h = rect(hwnd)
    return (round(l / ratio), round(t / ratio), round(w / ratio), round(h / ratio))


def settled_dip_rect(hwnd, timeout=8.0):
    """等窗口不再变再量。

    刚建出来那一帧会被内核压成 135x67，外壳的兜底随后抬回正常尺寸；
    在中间态量到的是塌缩值，会误判成「记忆没生效」。
    """
    deadline = time.monotonic() + timeout
    last = None
    while time.monotonic() < deadline:
        current = rect(hwnd)
        if last == current and current[2] > 202:
            return dip_rect(hwnd)
        last = current
        time.sleep(0.4)
    return dip_rect(hwnd)


def move_window(hwnd, geometry) -> None:
    ratio = scale(hwnd)
    user32.SetWindowPos(hwnd, 0,
                        int(geometry["x"] * ratio), int(geometry["y"] * ratio),
                        int(geometry["width"] * ratio), int(geometry["height"] * ratio),
                        SWP_NOZORDER | SWP_NOACTIVATE)


def remembered(settings_path: Path, needle: str):
    """settings.json 里那条记忆。key 带 tabId，所以按包含关系找。"""
    text = settings_path.read_text(encoding="utf-8", errors="replace")
    data = json.loads(text)
    for key, value in data.get("TarouWindowSizes", {}).items():
        if needle in key:
            return key, value
    return None, None


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--pid", type=int, required=True, help="外壳主进程 pid")
    parser.add_argument("--profile", default="Default", help="profile 名")
    args = parser.parse_args()

    settings_path = Path(os.environ.get("LOCALAPPDATA", "")) / "Grancypher" / \
        "Profiles" / args.profile / "settings.json"
    port = host_port()
    print("调试端口 {}  pid {}  配置 {}".format(port, args.pid, settings_path))

    # 只碰**本次**新建出来的句柄：外壳的主窗口同样是「Qt 顶层 + CEF 子窗口」，
    # 按这个特征去关「遗留弹窗」会把整个程序一起关掉。
    print("开跑前已经有 {} 个同类顶层窗口（不动它们）".format(len(popup_handles(args.pid))))

    with CDP.connect_browser(port) as cdp:
        session = attach_sw(cdp, port)
        if session is None:
            print("没找到太郎的 service_worker target")
            return 1
        tabs = evaluate(cdp, session, "chrome.tabs.query({}).then(t=>t.map(x=>x.id))")
        tab_id = tabs[0] if isinstance(tabs, list) and tabs else None
        if tab_id is None:
            print("拿不到 tabId")
            return 1
        expression = CREATE_WINDOW.replace("__TAB__", str(tab_id))

        def open_panel():
            before = popup_handles(args.pid)
            created = evaluate(cdp, session, expression, gesture=True)
            return created, wait_new_handle(args.pid, before)

        mark = log_offset()
        created, hwnd = open_panel()
        rect1 = settled_dip_rect(hwnd) if hwnd else None
        print("\n[1] 第一次开：{} -> {} hwnd=0x{:08x} {}".format(
            created, rect1 if rect1 else "没等到窗口",
            hwnd or 0, window_class(hwnd) if hwnd else ""))
        if hwnd is None:
            print(new_log(mark).strip())
            return 1

        # [2] 拖到别处：外部 SetWindowPos 和用户拖边框走同一条消息路径，
        # 外壳的防抖只看得见最终的几何。
        mark = log_offset()
        move_window(hwnd, MOVED)
        rect2 = settled_dip_rect(hwnd)
        time.sleep(1.5)  # 让 600ms 防抖先写完盘
        print("[2] 摆到 DIP {} -> 实际 {}".format(MOVED, rect2))
        print(new_log(mark).strip() or "(无新增日志)")
        key, value = remembered(settings_path, "/src/views/popup/main.html?WindowPanel")
        print("    配置里的记忆: {} -> {}".format(key, value))

        # [3] 关掉再开：第二次应该直接落在关闭前那个矩形上。
        user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
        time.sleep(3.0)
        if not pid_alive(args.pid):
            print("!! 关掉弹窗把进程带走了")
            return 1
        mark = log_offset()
        created, again = open_panel()
        rect3 = settled_dip_rect(again) if again else None
        print("\n[3] 第二次开：{} -> {}".format(created, rect3 if again else "没等到窗口"))
        print(new_log(mark).strip() or "(无新增日志)")

        key, value = remembered(settings_path, "/src/views/popup/main.html?WindowPanel")
        print("\n配置里的记忆: {} -> {}".format(key, value))
        same = rect3 is not None and all(
            abs(a - b) <= 1 for a, b in zip(rect2, rect3))
        print("结论：{}".format(
            "记忆生效，第二次开就落在上次摆好的 {}（宽高和位置一起）".format(rect3)
            if same else "没对上：摆好是 {}，重开是 {}".format(rect2, rect3)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
