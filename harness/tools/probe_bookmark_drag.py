"""Bookmark manager: drive a real drag over the bookmark tree.

The tree's dropEvent moves bookmarks itself, so the drop used to end with
Qt's own cleanup (clearOrRemove -> removeRows on the live selection) deleting
the row that was just dropped. That cleanup only runs on the real drag path
(QAbstractItemView::startDrag after drag->exec() returns MoveAction), so this
probe drives that path: it moves the system cursor — OLE's drag loop reads the
real cursor — and posts the matching mouse messages, because SendInput is
blocked on this machine. It only touches the manager window it opened, and
restores the cursor position afterwards.

Usage: python harness/tools/probe_bookmark_drag.py [--binary path]
"""
import argparse
import ctypes
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time
from ctypes import wintypes
from http.server import ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, wait_for, window_scale)
from probe_bookmark_manager import TITLE, bookmark  # noqa: E402
from probe_bookmark_bar import find_window, set_topmost, window_rect  # noqa: E402
from probe_sidebar_bookmarks import Handler, capture_composed  # noqa: E402

WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
MK_LBUTTON = 0x0001
LEFTDOWN = 0x0002
LEFTUP = 0x0004


def dip_center(rect, dx=0.5, dy=0.5):
    """Row rect (client DIP) -> a point in client DIP; dx/dy pick the drop band."""
    x, y, w, h = rect
    return (x + w * dx, y + h * dy)


class Injector:
    """Moves the real cursor and posts the matching messages to one window."""

    def __init__(self, top, origin, scale):
        self.top = top
        self.origin = origin
        self.scale = scale
        self.user32 = ctypes.WinDLL("user32")
        self.user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                             wintypes.WPARAM, wintypes.LPARAM]

    def _client(self, dip):
        return (round(dip[0] * self.scale), round(dip[1] * self.scale))

    def _screen(self, dip):
        return (round(self.origin[0] + dip[0] * self.scale),
                round(self.origin[1] + dip[1] * self.scale))

    def _post(self, message, dip, buttons):
        x, y = self._client(dip)
        self.user32.PostMessageW(self.top, message, buttons,
                                 ((y & 0xFFFF) << 16) | (x & 0xFFFF))

    def point(self, dip):
        sx, sy = self._screen(dip)
        assert self.user32.SetCursorPos(sx, sy), "SetCursorPos blocked"
        time.sleep(0.05)

    def click(self, dip):
        self.point(dip)
        self._post(WM_LBUTTONDOWN, dip, MK_LBUTTON)
        time.sleep(0.1)
        self._post(WM_LBUTTONUP, dip, 0)
        time.sleep(0.3)

    def press(self, dip):
        self.point(dip)
        ctypes.WinDLL("user32").mouse_event(LEFTDOWN, 0, 0, 0, 0)
        down = ctypes.WinDLL("user32").GetAsyncKeyState(0x01) & 0x8000
        assert down, "mouse_event blocked: button not logically down"

    def release(self, dip):
        self.point(dip)
        ctypes.WinDLL("user32").mouse_event(LEFTUP, 0, 0, 0, 0)
        time.sleep(0.4)

    def drag(self, src, dst, steps=14, hold=0.4):
        """Injected real drag: press, walk to dst, release there.

        OLE's drag loop reads the physical button state and the real cursor,
        so posted messages alone never produce the down->up transition that
        commits a drop; mouse_event does (SendInput is blocked here).
        """
        self.press(src)
        time.sleep(0.15)
        for step in range(1, steps + 1):
            t = step / steps
            self.point((src[0] + (dst[0] - src[0]) * t,
                        src[1] + (dst[1] - src[1]) * t))
        time.sleep(hold)
        self.release(dst)


def client_origin(top):
    user32 = ctypes.WinDLL("user32")
    user32.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
    point = wintypes.POINT(0, 0)
    assert user32.ClientToScreen(top, ctypes.byref(point))
    return point.x, point.y


def activate(top):
    """Focus the manager: Qt only routes synthetic mouse input to the active
    top-level window, and SetForegroundWindow across processes needs the
    AttachThreadInput trick to get past the focus lock."""
    user32 = ctypes.WinDLL("user32")
    kernel32 = ctypes.WinDLL("kernel32")
    user32.GetForegroundWindow.restype = wintypes.HWND
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
    foreground = user32.GetForegroundWindow()
    other = user32.GetWindowThreadProcessId(foreground, None) if foreground else 0
    user32.AttachThreadInput.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.BOOL]
    mine = kernel32.GetCurrentThreadId()
    user32.AttachThreadInput(other, mine, True)
    user32.BringWindowToTop(top)
    user32.SetForegroundWindow(top)
    user32.SetActiveWindow(top)
    user32.AttachThreadInput(other, mine, False)
    return user32.GetForegroundWindow()


def row_geometry(log_text):
    """Latest geometry block: id -> (x, y, w, h) in window-client DIP."""
    rows = {}
    for match in re.finditer(
            r"\[bm\] 行 (\S+) @ (-?\d+),(-?\d+) (\d+)x(\d+)", log_text):
        rows[match.group(1)] = tuple(int(match.group(i)) for i in range(2, 6))
    return rows


def last_geometry_block(log_text):
    """Ids of the trailing [bm] 行 block — the tree as drawn after the last drop."""
    rows = []
    for line in reversed(log_text.splitlines()):
        match = re.search(r"\[bm\] 行 (\S+) @", line)
        if match:
            rows.append(match.group(1))
        elif rows:
            break
    return list(reversed(rows))


def drop_lines(log_text):
    return re.findall(r"\[bm\] 拖放：[^\n]*", log_text)


def settle_lines(log_text):
    return re.findall(r"\[bm\] 拖放收尾后行数=(\d+) 源=(\S+)", log_text)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    enable_dpi_awareness()

    run_dir = Path(tempfile.mkdtemp(prefix="grancypher_bookmark_drag_"))
    profile = run_dir / "Grancypher/Profiles/BmDrag"
    profile.mkdir(parents=True)
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    base = f"http://127.0.0.1:{server.server_port}/"
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": base + "a",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "ColorMode": "Light",
        "WindowWidth": 900,
        "WindowHeight": 780,
        "WindowX": 60,
        "WindowY": 40,
        "SidebarOnLeft": True,
        "BookmarkBarMode": "Integrated",
    }), encoding="utf-8")
    # 顶层顺序：f1(含 b1) / a / c / d —— 一共 5 行。
    (profile / "bookmarks.json").write_text(json.dumps([
        bookmark("f1", None, "文件夹", folder=True, text="F"),
        bookmark("b1", "f1", "箱内", base + "b1"),
        bookmark("a", None, "甲", base + "a", text="A"),
        bookmark("c", None, "乙", base + "c", text="C"),
        bookmark("d", None, "丙", base + "d", text="D"),
    ]), encoding="utf-8")
    (profile / "shell_ui.json").write_text(
        json.dumps({"address_bar_visible": False}), encoding="utf-8")

    env = dict(os.environ, LOCALAPPDATA=str(run_dir),
               GRANCYPHER_OPEN_BOOKMARK_MANAGER="1",
               GRANCYPHER_LOG_BM_ROWS="1")
    log = run_dir / "grancypher_host.log"
    if log.exists():
        log.unlink()
    original_cursor = wintypes.POINT(0, 0)
    ctypes.WinDLL("user32").GetCursorPos(ctypes.byref(original_cursor))
    stderr = (run_dir / "stderr-drag.log").open("w", encoding="utf-8")
    process = subprocess.Popen([str(args.binary), "--profile", "BmDrag"],
                               cwd=run_dir, env=env, stdout=stderr,
                               stderr=stderr,
                               creationflags=subprocess.CREATE_NO_WINDOW)

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") \
            if log.exists() else ""

    manager = None
    try:
        wait_for(lambda: "主框架加载完成" in text())
        manager = wait_for(lambda: find_window(process.pid, TITLE), timeout=25)
        scale = window_scale(manager)
        set_topmost(manager, True)
        user32 = ctypes.WinDLL("user32")
        user32.SetWindowPos.argtypes = [wintypes.HWND, ctypes.c_void_p,
                                        wintypes.INT, wintypes.INT,
                                        wintypes.INT, wintypes.INT,
                                        wintypes.UINT]
        user32.SetWindowPos(manager, ctypes.c_void_p(-1), 120, 80, 0, 0,
                            0x0001 | 0x0040)  # NOSIZE | SHOWWINDOW
        time.sleep(0.4)
        foreground = activate(manager)
        origin = client_origin(manager)
        print(f"manager={manager:#x} scale={scale:.2f} client_origin={origin} "
              f"rect={window_rect(manager)} foreground={foreground:#x}")
        inject = Injector(manager, origin, scale)
        rows = wait_for(lambda: row_geometry(text()))
        print("rows:", rows)
        capture_composed(manager).save(run_dir / "manager-rows.png")
        assert sorted(rows) == sorted(["f1", "b1", "a", "c", "d"]), rows

        # 对照点击：证明坐标映射没错（选中的就是点的那一行）。
        inject.click(dip_center(rows["a"]))
        if "[bm] 选中=a" not in text():
            inject.click(dip_center(rows["a"]))
        wait_for(lambda: "[bm] 选中=a" in text(), timeout=8)
        assert "[bm] 选中=c" not in text(), "click hit the wrong row"
        print("control click OK: 选中=a")

        # 1) 顶层重排：把 a 放到 c 下边缘之后。
        inject.drag(dip_center(rows["a"]), dip_center(rows["c"], dy=0.94))
        drops = wait_for(lambda: settle_lines(text()) and drop_lines(text()))
        print("drop:", drops[-1])
        print("settle:", settle_lines(text())[-1:])
        assert "源=a" in drops[-1] and "目标=c" in drops[-1], drops[-1]
        assert "移动=是" in drops[-1], drops[-1]
        assert settle_lines(text())[-1] == ("5", "a"), settle_lines(text())
        drawn = last_geometry_block(text())
        print("drawn:", drawn)
        assert drawn == ["f1", "b1", "c", "a", "d"], drawn

        # 2) 归入文件夹：把 c 拖到 f1 那一行的正中（OnItem）。
        rows = row_geometry(text())
        inject.drag(dip_center(rows["c"]), dip_center(rows["f1"]))
        drops = drop_lines(text())
        print("drop:", drops[-1])
        print("settle:", settle_lines(text())[-1:])
        assert "源=c" in drops[-1] and "目标=f1" in drops[-1], drops[-1]
        assert "落点=2" in drops[-1] and "移动=是" in drops[-1], drops[-1]
        assert settle_lines(text())[-1] == ("5", "c"), settle_lines(text())
        drawn = last_geometry_block(text())
        print("drawn:", drawn)
        # kInside 插在文件夹之后 = 成为第一个子项，所以 c 排到 b1 前面。
        assert drawn == ["f1", "c", "b1", "a", "d"], drawn
        saved = json.loads((profile / "bookmarks.json").read_text(encoding="utf-8"))
        by_id = {row["Id"]: row for row in saved}
        assert by_id["c"]["ParentId"] == "f1", by_id["c"]
        print("persisted:", [(row["Id"], row.get("ParentId")) for row in saved])

        # 3) 落在列表下方空白处 = 移到顶层末尾；d 本来就在末尾，所以是无操作。
        #    这一放以前同样会删行：dropEvent 一接受，exec 就返回 Move，Qt 的收尾
        #    removeRows 拿的是当前选区。（拖回自己那一格被 Qt 的 droppingOnItself
        #    直接挡在 dropEvent 之外，到不了我们的处理函数。）
        rows = row_geometry(text())
        x, y, _w, h = rows["d"]
        inject.drag(dip_center(rows["d"]), (x + h, y + h + 60))
        drops = drop_lines(text())
        print("drop:", drops[-1])
        print("settle:", settle_lines(text())[-1:])
        assert "源=d" in drops[-1] and "目标=顶层末尾" in drops[-1], drops[-1]
        assert "移动=否" in drops[-1], drops[-1]
        assert settle_lines(text())[-1] == ("5", "d"), settle_lines(text())
        drawn = last_geometry_block(text())
        print("drawn:", drawn)
        assert drawn == ["f1", "c", "b1", "a", "d"], drawn
        print("drag paths OK: reorder / into folder / no-op all keep 5 rows")

        close_window(process.pid)
        code = process.wait(timeout=25)
        print("host exit:", code)
        assert code == 0
    finally:
        stderr.close()
        ctypes.WinDLL("user32").SetCursorPos(original_cursor.x, original_cursor.y)
        if manager:
            set_topmost(manager, False)
        server.shutdown()
        if process.poll() is None:
            close_window(process.pid)
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(process.pid),
                                "/T", "/F"], capture_output=True)
        print("Log:", log)


if __name__ == "__main__":
    main()
