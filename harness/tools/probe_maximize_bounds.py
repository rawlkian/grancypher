"""量一下最大化窗口矩形，确认底部白带没了。

用法：python harness/tools/probe_maximize_bounds.py [--keep]

流程：起 exe -> 找到 Qt 顶层窗口 -> 记录矩形 -> ShowWindow(SW_MAXIMIZE)
-> 再记录矩形 -> 从屏幕 DC 抓底部一条，看有没有盖住任务栏的纯色带。
"""
import ctypes
import json
import os
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from ctypes import wintypes
from pathlib import Path

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
dwmapi = ctypes.WinDLL("dwmapi", use_last_error=True)

SW_MAXIMIZE = 3
SW_RESTORE = 9
SPI_GETWORKAREA = 48
PW_RENDERFULLCONTENT = 2
DWMWA_EXTENDED_FRAME_BOUNDS = 9


class RECT(ctypes.Structure):
    _fields_ = [("left", ctypes.c_long), ("top", ctypes.c_long),
                ("right", ctypes.c_long), ("bottom", ctypes.c_long)]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wintypes.DWORD), ("biWidth", ctypes.c_long),
                ("biHeight", ctypes.c_long), ("biPlanes", wintypes.WORD),
                ("biBitCount", wintypes.WORD), ("biCompression", wintypes.DWORD),
                ("biSizeImage", wintypes.DWORD), ("biXPelsPerMeter", ctypes.c_long),
                ("biYPelsPerMeter", ctypes.c_long), ("biClrUsed", wintypes.DWORD),
                ("biClrImportant", wintypes.DWORD)]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", wintypes.DWORD * 3)]


ENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)


def enable_dpi_awareness():
    try:
        user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
    except Exception:
        pass


def class_name(hwnd):
    buf = ctypes.create_unicode_buffer(256)
    user32.GetClassNameW(hwnd, buf, 256)
    return buf.value


def window_text(hwnd):
    buf = ctypes.create_unicode_buffer(512)
    user32.GetWindowTextW(hwnd, buf, 512)
    return buf.value


def find_shell(pid):
    """找该进程面积最大的可见顶层窗口（Qt 类名带版本号，按 pid 更稳）。"""
    found = []

    def collect(hwnd, _param):
        if not user32.IsWindowVisible(hwnd):
            return True
        win_pid = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(win_pid))
        if win_pid.value != pid:
            return True
        if user32.GetParent(hwnd):
            return True
        found.append(hwnd)
        return True

    user32.EnumWindows(ENUMPROC(collect), 0)
    if not found:
        return None

    def area(hwnd):
        r = RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(r))
        return (r.right - r.left) * (r.bottom - r.top)

    return max(found, key=area)


def report(tag, hwnd):
    r = RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    c = RECT()
    user32.GetClientRect(hwnd, ctypes.byref(c))
    pt = wintypes.POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(pt))
    ext = RECT()
    dwmapi.DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS,
                                 ctypes.byref(ext), ctypes.sizeof(ext))
    work = RECT()
    user32.SystemParametersInfoW(SPI_GETWORKAREA, 0, ctypes.byref(work), 0)
    print("%s win=(%d,%d,%d,%d) %dx%d | client origin=(%d,%d) size=%dx%d | "
          "dwm=(%d,%d,%d,%d) | work=(%d,%d,%d,%d) | zoomed=%d" % (
              tag, r.left, r.top, r.right, r.bottom,
              r.right - r.left, r.bottom - r.top,
              pt.x, pt.y, c.right, c.bottom,
              ext.left, ext.top, ext.right, ext.bottom,
              work.left, work.top, work.right, work.bottom,
              bool(user32.IsZoomed(hwnd))))
    return r, c, work


def grab_screen(path, crop=None):
    """从屏幕 DC 抓整屏（或裁剪一块）。"""
    vsm = user32.GetSystemMetrics
    sw, sh = vsm(0), vsm(1)
    screen = user32.GetDC(None)
    mem = gdi32.CreateCompatibleDC(screen)
    bmp = gdi32.CreateCompatibleBitmap(screen, sw, sh)
    gdi32.SelectObject(mem, bmp)
    gdi32.BitBlt(mem, 0, 0, sw, sh, screen, 0, 0, 0x00CC0020)
    info = BITMAPINFO()
    info.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    info.bmiHeader.biWidth = sw
    info.bmiHeader.biHeight = -sh
    info.bmiHeader.biPlanes = 1
    info.bmiHeader.biBitCount = 32
    info.bmiHeader.biCompression = 0
    buf = ctypes.create_string_buffer(sw * sh * 4)
    gdi32.GetDIBits(mem, bmp, 0, sh, buf, ctypes.byref(info), 0)
    pixels = buf.raw
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(None, screen)
    x, y, w, h = crop or (0, 0, sw, sh)
    w = min(w, sw - x)
    h = min(h, sh - y)
    stride = w * 4
    out = bytearray(stride * h)
    for row in range(h):
        src = ((y + row) * sw + x) * 4
        out[row * stride:(row + 1) * stride] = pixels[src:src + stride]
    write_png(path, w, h, bytes(out), stride)
    print("saved %s (%dx%d at %d,%d)" % (path, w, h, x, y))
    return pixels, sw, sh


def png_chunk(tag, data):
    head = struct.pack(">I", len(data)) + tag + data
    return head + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)


def write_png(path, width, height, bgra, stride):
    rows = []
    for y in range(height):
        line = bytearray(width * 3)
        src = y * stride
        for x in range(width):
            line[x * 3] = bgra[src + x * 4 + 2]
            line[x * 3 + 1] = bgra[src + x * 4 + 1]
            line[x * 3 + 2] = bgra[src + x * 4]
        rows.append(bytes(line))
    raw = b"".join(b"\x00" + row for row in rows)
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    blob = (b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", ihdr) +
            png_chunk(b"IDAT", zlib.compress(raw, 6)) + png_chunk(b"IEND", b""))
    with open(path, "wb") as handle:
        handle.write(blob)


def row_colors(pixels, sw, y, sample=40):
    """某一行上的颜色分布（按 x 均匀取样）。"""
    seen = {}
    for i in range(sample):
        x = int(i * (sw - 1) / (sample - 1))
        p = (y * sw + x) * 4
        color = (pixels[p + 2], pixels[p + 1], pixels[p])
        seen[color] = seen.get(color, 0) + 1
    return sorted(seen.items(), key=lambda kv: -kv[1])[:3]


def main():
    enable_dpi_awareness()
    keep = "--keep" in sys.argv
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    out_dir = os.path.join(root, "harness", "out")
    exe = os.path.join(out_dir, "grancypher_qt.exe")
    # 必须用探针自己的 profile。不带 --profile 起的话它会落到 Default 上，
    # 撞上用户正在跑的那份实例的配置租约——宿主走「同一配置已有实例在运行，
    # 已把它的窗口调到前台」，探针没窗口可量，还把用户的窗口抢到了前台。
    run = Path(tempfile.mkdtemp(prefix="grancypher_maxbounds_"))
    profile = run / "Grancypher" / "Profiles" / "MaxBounds"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": "about:blank",
        "CheckForUpdatesOnStartup": False,
        "RuntimeLogEnabled": False,
        "WindowWidth": 900,
        "WindowHeight": 700,
        "WindowX": 120,
        "WindowY": 60,
        "CacheDirectory": str(run / "gbf-cache"),
        "CookiesDirectory": str(profile / "WebView2"),
    }), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run))
    proc = subprocess.Popen([exe, "--profile", "MaxBounds"], cwd=out_dir, env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    print("pid", proc.pid)
    print("隔离产物目录:", run)
    hwnd = None
    for _ in range(120):
        time.sleep(0.5)
        hwnd = find_shell(proc.pid)
        if hwnd:
            break
    if not hwnd:
        proc.kill()
        raise SystemExit("没找到窗口")
    print("hwnd=0x%x class=%s title=%r" % (hwnd, class_name(hwnd), window_text(hwnd)))
    report("初始 ", hwnd)

    user32.ShowWindow(hwnd, SW_MAXIMIZE)
    time.sleep(3.0)
    win, client, work = report("最大化 ", hwnd)

    pixels, sw, sh = grab_screen(
        os.path.join(out_dir, "maxband_bottom.png"),
        crop=(0, max(0, work.bottom - 30), work.right - work.left, 160))
    bottom = min(sh, max(work.bottom + 5, client.bottom))
    print("工作区底 y=%d，窗口底 y=%d" % (work.bottom, win.bottom))
    for y in range(work.bottom - 24, bottom + 4, 8):
        if 0 <= y < sh:
            print("y=%-5d %s" % (y, row_colors(pixels, sw, y)))
    if not keep:
        user32.ShowWindow(hwnd, SW_RESTORE)
        time.sleep(1.0)
        report("还原 ", hwnd)
        proc.terminate()
        time.sleep(1.5)
        if proc.poll() is None:
            proc.kill()


if __name__ == "__main__":
    main()
