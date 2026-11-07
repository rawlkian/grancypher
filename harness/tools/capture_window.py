"""抓取指定窗口的屏幕截图，存成 PNG（可裁剪、可整数倍降采样）。

为什么不用 PowerShell 的 Add-Type：那个沙箱会拦。纯 ctypes + zlib 足够，
而且不依赖 Pillow。

为什么要从**屏幕 DC** 抓而不是窗口 DC：Chrome 的画面走 GPU 合成，
窗口 DC 上拿不到，BitBlt 出来是黑的。屏幕 DC 抓到的是桌面合成后的结果。

用法：
  python capture_window.py <类名> <输出路径> [--title T] [--crop x,y,w,h]
                            [--scale N] [--probe]
"""

import ctypes
import struct
import sys
import zlib
from ctypes import wintypes

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)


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


ENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)


def enable_dpi_awareness():
    # -4 = DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2。
    # 不设的话 GetWindowRect 返回被虚拟化过的坐标，截出来会错位。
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


def probe(hwnd, depth=0, max_depth=4):
    """打印子窗口层级：类名、样式、位置、客户区。"""
    rect = RECT()
    client = RECT()
    pad = "  " * depth
    children = []

    def collect(child, _param):
        children.append(child)
        return True

    user32.EnumChildWindows(hwnd, ENUMPROC(collect), 0)
    for child in children:
        user32.GetWindowRect(child, ctypes.byref(rect))
        user32.GetClientRect(child, ctypes.byref(client))
        style = user32.GetWindowLongW(child, -16) & 0xFFFFFFFF
        visible = bool(user32.IsWindowVisible(child))
        print("%s%s style=0x%08X vis=%d pos=(%d,%d) size=%dx%d client=%dx%d "
              "title=%r" % (
                  pad, class_name(child), style, visible,
                  rect.left, rect.top,
                  rect.right - rect.left, rect.bottom - rect.top,
                  client.right, client.bottom, window_text(child)[:40]))
    print("%s共 %d 个子窗口（EnumChildWindows 是递归的）" % (pad, len(children)))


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


def capture(hwnd, out_path, crop=None, scale=1):
    rect = RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    full_w = rect.right - rect.left
    full_h = rect.bottom - rect.top
    if full_w <= 0 or full_h <= 0:
        raise SystemExit("窗口尺寸无效: %dx%d" % (full_w, full_h))

    screen = user32.GetDC(None)
    mem = gdi32.CreateCompatibleDC(screen)
    bitmap = gdi32.CreateCompatibleBitmap(screen, full_w, full_h)
    gdi32.SelectObject(mem, bitmap)
    gdi32.BitBlt(mem, 0, 0, full_w, full_h, screen, rect.left, rect.top,
                 0x00CC0020)

    info = BITMAPINFO()
    info.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    info.bmiHeader.biWidth = full_w
    info.bmiHeader.biHeight = -full_h  # 负数 = 自上而下
    info.bmiHeader.biPlanes = 1
    info.bmiHeader.biBitCount = 32
    info.bmiHeader.biCompression = 0

    buffer = ctypes.create_string_buffer(full_w * full_h * 4)
    gdi32.GetDIBits(mem, bitmap, 0, full_h, buffer, ctypes.byref(info), 0)
    pixels = buffer.raw

    gdi32.DeleteObject(bitmap)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(None, screen)

    if crop:
        cx, cy, cw, ch = crop
        cw = min(cw, full_w - cx)
        ch = min(ch, full_h - cy)
        stride = cw * 4
        out = bytearray(stride * ch)
        for y in range(ch):
            src = ((cy + y) * full_w + cx) * 4
            out[y * stride:(y + 1) * stride] = pixels[src:src + stride]
        pixels, width, height = bytes(out), cw, ch
    else:
        width, height = full_w, full_h

    # 整数倍盒式降采样。只为了把图缩到能贴进对话，不做任何美化。
    if scale > 1:
        nw = max(1, width // scale)
        nh = max(1, height // scale)
        out = bytearray(nw * nh * 4)
        for y in range(nh):
            for x in range(nw):
                r = g = b = 0
                count = 0
                for dy in range(scale):
                    base = ((y * scale + dy) * width + x * scale) * 4
                    for dx in range(scale):
                        p = base + dx * 4
                        if p + 3 < len(pixels):
                            b += pixels[p]
                            g += pixels[p + 1]
                            r += pixels[p + 2]
                            count += 1
                if count:
                    o = (y * nw + x) * 4
                    out[o] = b // count
                    out[o + 1] = g // count
                    out[o + 2] = r // count
                    out[o + 3] = 255
        pixels, width, height = bytes(out), nw, nh

    write_png(out_path, width, height, pixels, width * 4)
    print("saved %s (%dx%d)" % (out_path, width, height))


def main(argv):
    class_name_arg = argv[1]
    out_path = argv[2]
    title = None
    crop = None
    scale = 1
    resize = None
    do_probe = False

    index = 3
    while index < len(argv):
        if argv[index] == "--title":
            title = argv[index + 1]
            index += 2
        elif argv[index] == "--crop":
            crop = tuple(int(v) for v in argv[index + 1].split(","))
            index += 2
        elif argv[index] == "--scale":
            scale = int(argv[index + 1])
            index += 2
        elif argv[index] == "--resize":
            resize = tuple(int(v) for v in argv[index + 1].split(","))
            index += 2
        elif argv[index] == "--probe":
            do_probe = True
            index += 1
        else:
            index += 1

    enable_dpi_awareness()
    hwnd = user32.FindWindowW(class_name_arg, title)
    if not hwnd:
        raise SystemExit("找不到窗口: %s" % class_name_arg)

    user32.ShowWindow(hwnd, 9)  # SW_RESTORE
    user32.SetForegroundWindow(hwnd)
    # SetForegroundWindow 常被 Windows 的前台锁拦下（后台进程无权抢焦点），
    # 那样从屏幕 DC 抓到的是压在目标窗口上面的别的程序。置顶是唯一可靠的强制手段。
    hwnd_topmost = ctypes.c_void_p(-1)   # HWND_TOPMOST
    hwnd_notopmost = ctypes.c_void_p(-2)  # HWND_NOTOPMOST
    flags = 0x0001 | 0x0002 | 0x0010 | 0x0040  # NOSIZE|NOMOVE|NOACTIVATE|SHOWWINDOW
    user32.SetWindowPos(hwnd, hwnd_topmost, 0, 0, 0, 0, flags)
    kernel32.Sleep(900)

    if resize:
        rect = RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        user32.SetWindowPos(hwnd, None, rect.left, rect.top,
                            resize[0], resize[1], 0x0004)  # SWP_NOZORDER
        kernel32.Sleep(1200)

    if do_probe:
        rect = RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        print("外壳窗口 rect=(%d,%d)-(%d,%d)" % (
            rect.left, rect.top, rect.right, rect.bottom))
        probe(hwnd)

    capture(hwnd, out_path, crop, scale)

    # 抓完立刻取消置顶，别让被截的窗口一直压在别人头上。
    user32.SetWindowPos(hwnd, ctypes.c_void_p(-2), 0, 0, 0, 0,
                        0x0001 | 0x0002 | 0x0010)


if __name__ == "__main__":
    main(sys.argv)
