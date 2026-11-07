"""用 PrintWindow 抓窗口内容，绕开 z-order 和最小化。

为什么要这个工具：从屏幕 DC 抓依赖窗口真的显示在桌面上、真的在最前面。
CEF 的窗口在后台启动时会被系统压到最小化，屏幕 DC 抓到的就是别的程序。
PrintWindow + PW_RENDERFULLCONTENT(2) 让窗口自己把自己的像素画出来，
不看 z-order。对 DWM 合成的窗口（Chrome/CEF）在 Win8.1+ 有效。

用法：
  python print_window.py <类名> <输出路径> [--title T] [--child]
  python print_window.py - <输出路径> --proc grancypher_qt.exe

  `--proc` 按进程名找窗口，用于 Qt 外壳：Qt 顶层窗口类名带版本号
  （`Qt683QWindowIcon`），换 Qt 版本就失效；而且 Ela 的菜单/提示也是同名顶层
  窗口，标题会继承主窗口，所以按面积取最大的那个。
"""

import ctypes
import os
import struct
import sys
import zlib
from ctypes import wintypes

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

PROCESS_QUERY_LIMITED_INFORMATION = 0x1000


class RECT(ctypes.Structure):
    _fields_ = [("left", ctypes.c_long), ("top", ctypes.c_long),
                ("right", ctypes.c_long), ("bottom", ctypes.c_long)]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ("biSize", wintypes.DWORD), ("biWidth", ctypes.c_long),
        ("biHeight", ctypes.c_long), ("biPlanes", wintypes.WORD),
        ("biBitCount", wintypes.WORD), ("biCompression", wintypes.DWORD),
        ("biSizeImage", wintypes.DWORD), ("biXPelsPerMeter", ctypes.c_long),
        ("biYPelsPerMeter", ctypes.c_long), ("biClrUsed", wintypes.DWORD),
        ("biClrImportant", wintypes.DWORD),
    ]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER),
                ("bmiColors", wintypes.DWORD * 3)]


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


def window_area(hwnd):
    rect = RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    return (rect.right - rect.left) * (rect.bottom - rect.top)


def process_image(pid):
    """返回 pid 对应的 exe 完整路径，拿不到就返回空串。"""
    handle = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not handle:
        return ""
    try:
        size = wintypes.DWORD(1024)
        buf = ctypes.create_unicode_buffer(size.value)
        if kernel32.QueryFullProcessImageNameW(handle, 0, buf, ctypes.byref(size)):
            return buf.value
        return ""
    finally:
        kernel32.CloseHandle(handle)


def find_by_process(proc_name, pid=None):
    """按 exe 名找面积最大的可见顶层窗口。

    给了 pid 就只在那一个进程里找。按镜像名找在 Qt 时代会误伤：发行包里的产物和
    探针产物同名，于是截图截到的是用户正在玩的那个窗口。
    """
    target = proc_name.lower()
    if not target.endswith(".exe"):
        target += ".exe"
    found = []

    def collect(hwnd, _param):
        if not user32.IsWindowVisible(hwnd):
            return True
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if pid is not None and owner.value != pid:
            return True
        image = process_image(owner.value)
        if image and os.path.basename(image).lower() == target:
            found.append(hwnd)
        return True

    proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    user32.EnumWindows(proc(collect), 0)
    if not found:
        return None
    return max(found, key=window_area)


def main(argv):
    class_arg = argv[1] if argv[1] != "-" else None
    out_path = argv[2]
    title = None
    child = False
    crop = None
    scale = 1
    proc_name = None
    pid_filter = None
    hwnd = None
    index = 3
    while index < len(argv):
        if argv[index] == "--title":
            title = argv[index + 1]
            index += 2
        elif argv[index] == "--proc":
            proc_name = argv[index + 1]
            index += 2
        elif argv[index] == "--pid":
            pid_filter = int(argv[index + 1])
            index += 2
        elif argv[index] == "--hwnd":
            hwnd = int(argv[index + 1], 0)
            index += 2
        elif argv[index] == "--child":
            child = True
            index += 1
        elif argv[index] == "--crop":
            crop = tuple(int(v) for v in argv[index + 1].split(","))
            index += 2
        elif argv[index] == "--scale":
            scale = int(argv[index + 1])
            index += 2
        else:
            index += 1

    try:
        user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
    except Exception:
        pass

    if hwnd is not None:
        pass
    elif proc_name:
        hwnd = find_by_process(proc_name, pid=pid_filter)
        if not hwnd:
            raise SystemExit("找不到进程 %s%s 的窗口" % (
                proc_name, "（pid %d）" % pid_filter if pid_filter else ""))
    else:
        hwnd = user32.FindWindowW(class_arg, title)
        if not hwnd:
            raise SystemExit("找不到窗口: %s" % class_arg)

    if child:
        found = []

        def collect(h, _p):
            found.append(h)
            return True

        proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        user32.EnumChildWindows(hwnd, proc(collect), 0)
        best = None
        best_area = 0
        for h in found:
            r = RECT()
            user32.GetWindowRect(h, ctypes.byref(r))
            area = (r.right - r.left) * (r.bottom - r.top)
            if area > best_area:
                best_area, best = area, h
        hwnd = best
        if not hwnd:
            raise SystemExit("没有子窗口")

    rect = RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    width = rect.right - rect.left
    height = rect.bottom - rect.top
    print("目标 %s rect=(%d,%d) size=%dx%d iconic=%d" % (
        hex(hwnd), rect.left, rect.top, width, height, bool(user32.IsIconic(hwnd))))

    screen = user32.GetDC(None)
    mem = gdi32.CreateCompatibleDC(screen)
    bitmap = gdi32.CreateCompatibleBitmap(screen, width, height)
    gdi32.SelectObject(mem, bitmap)

    # 2 = PW_RENDERFULLCONTENT
    ok = user32.PrintWindow(hwnd, mem, 2)
    print("PrintWindow 返回", ok)

    info = BITMAPINFO()
    info.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    info.bmiHeader.biWidth = width
    info.bmiHeader.biHeight = -height
    info.bmiHeader.biPlanes = 1
    info.bmiHeader.biBitCount = 32
    info.bmiHeader.biCompression = 0

    buffer = ctypes.create_string_buffer(width * height * 4)
    gdi32.GetDIBits(mem, bitmap, 0, height, buffer, ctypes.byref(info), 0)
    pixels = buffer.raw

    # 统计非零像素，判断是不是全黑
    nonzero = sum(1 for i in range(0, len(pixels), 4 * 97) if pixels[i])
    print("采样非零像素 %d" % nonzero)

    gdi32.DeleteObject(bitmap)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(None, screen)

    if crop:
        cx, cy, cw, ch = crop
        cw = min(cw, width - cx)
        ch = min(ch, height - cy)
        stride = cw * 4
        out = bytearray(stride * ch)
        for y in range(ch):
            src = ((cy + y) * width + cx) * 4
            out[y * stride:(y + 1) * stride] = pixels[src:src + stride]
        pixels, width, height = bytes(out), cw, ch

    # 整数倍盒式降采样，只为把图缩到能贴进对话。
    if scale > 1:
        nw = max(1, width // scale)
        nh = max(1, height // scale)
        out = bytearray(nw * nh * 4)
        for y in range(nh):
            for x in range(nw):
                b = g = r = 0
                for dy in range(scale):
                    base = ((y * scale + dy) * width + x * scale) * 4
                    for dx in range(scale):
                        p = base + dx * 4
                        if p + 3 < len(pixels):
                            b += pixels[p]
                            g += pixels[p + 1]
                            r += pixels[p + 2]
                count = scale * scale
                o = (y * nw + x) * 4
                out[o] = b // count
                out[o + 1] = g // count
                out[o + 2] = r // count
                out[o + 3] = 255
        pixels, width, height = bytes(out), nw, nh

    write_png(out_path, width, height, pixels, width * 4)
    print("saved %s (%dx%d)" % (out_path, width, height))


if __name__ == "__main__":
    main(sys.argv)
