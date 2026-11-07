"""生成一套用于验证「贴图渲染」的测试皮肤。

为什么需要它：真正的皮肤图由用户提供，但在拿到之前必须证明
「PNG 解码 → Direct2D 位图 → 九宫格贴到窗口上」这条链路是通的，
而且九宫格的切分是对的。

所以这套图故意做成**每个区域颜色不同**：
四角分别是红/绿/蓝/黄，四边是品红/青/橙/紫，中间完全透明。
截图一看就知道四角有没有被拉伸、边缘有没有串色。

纯 ctypes + zlib，不依赖 Pillow。

用法：
  python make_test_skin.py <输出目录>
"""

import os
import struct
import sys
import zlib


def png_chunk(tag, data):
    head = struct.pack(">I", len(data)) + tag + data
    return head + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)


def write_rgba(path, width, height, pixels):
    """pixels: 行优先的 (r,g,b,a) 元组列表。"""
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # filter type 0
        for x in range(width):
            raw.extend(pixels[y * width + x])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    blob = (b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", ihdr) +
            png_chunk(b"IDAT", zlib.compress(bytes(raw), 9)) +
            png_chunk(b"IEND", b""))
    with open(path, "wb") as handle:
        handle.write(blob)


def make_frame(size, inset):
    """边框图：四角四色，四边四色，中间透明。"""
    pixels = [(0, 0, 0, 0)] * (size * size)
    colors = {
        "tl": (220, 60, 60, 255),
        "tr": (60, 200, 90, 255),
        "bl": (70, 120, 230, 255),
        "br": (240, 200, 60, 255),
        "top": (220, 70, 200, 255),
        "bottom": (60, 210, 220, 255),
        "left": (240, 150, 60, 255),
        "right": (150, 90, 220, 255),
    }
    rows = list(pixels)
    for y in range(size):
        for x in range(size):
            left = x < inset
            right = x >= size - inset
            top = y < inset
            bottom = y >= size - inset
            if not (left or right or top or bottom):
                continue  # 中间透明
            if top and left:
                color = colors["tl"]
            elif top and right:
                color = colors["tr"]
            elif bottom and left:
                color = colors["bl"]
            elif bottom and right:
                color = colors["br"]
            elif top:
                color = colors["top"]
            elif bottom:
                color = colors["bottom"]
            elif left:
                color = colors["left"]
            else:
                color = colors["right"]
            # 最外圈压暗一点，方便看出边框是否贴合窗口边缘。
            if x == 0 or y == 0 or x == size - 1 or y == size - 1:
                color = (color[0] // 2, color[1] // 2, color[2] // 2, 255)
            rows[y * size + x] = color
    return rows


def make_frame_dark(size, inset):
    """真实感边框：外圈阴影 + 1px 描边 + 圆角，中间透明。

    这就是「贴图代替逐像素异形」的实际形态：圆角由 alpha 通道表现，
    窗口本身仍是矩形。
    """
    radius = 14.0
    rows = [(0, 0, 0, 0)] * (size * size)
    out = list(rows)
    for y in range(size):
        for x in range(size):
            # 到内缩矩形的距离（负数表示在内部）
            dx = max(inset - x, x - (size - 1 - inset), 0)
            dy = max(inset - y, y - (size - 1 - inset), 0)
            if dx == 0 and dy == 0:
                continue  # 中间透明

            # 圆角：在四个角上按到圆心的距离算
            corner = 0.0
            if x < inset and y < inset:
                corner = max(0.0, radius - ((inset - x) ** 2 + (inset - y) ** 2) ** 0.5)
            elif x >= size - inset and y < inset:
                corner = max(0.0, radius - ((x - (size - inset)) ** 2 + (inset - y) ** 2) ** 0.5)
            elif x < inset and y >= size - inset:
                corner = max(0.0, radius - ((inset - x) ** 2 + (y - (size - inset)) ** 2) ** 0.5)
            elif x >= size - inset and y >= size - inset:
                corner = max(0.0, radius - ((x - (size - inset)) ** 2 + (y - (size - inset)) ** 2) ** 0.5)

            dist = max(dx, dy) + corner  # 0 = 最靠内，越大越靠外
            if dist > inset:
                continue

            t = dist / inset  # 0 内 -> 1 外
            if t > 0.92:
                # 最外圈：深色描边
                out[y * size + x] = (12, 13, 16, 255)
            elif t > 0.86:
                # 内描边高光
                out[y * size + x] = (86, 92, 106, 235)
            else:
                # 阴影带：越往外越透明
                alpha = int(210 * (1.0 - (t / 0.86) ** 2))
                out[y * size + x] = (8, 9, 12, max(0, min(255, alpha)))
    return out


def make_titlebar_dark(width, height):
    """真实感标题栏：竖向渐变 + 左侧强调条 + 底部分隔线。"""
    pixels = []
    for y in range(height):
        for x in range(width):
            if y == height - 1:
                pixels.append((16, 17, 21, 255))
                continue
            if x < 3:
                pixels.append((91, 141, 239, 255))
                continue
            t = y / max(1, height - 2)
            r = int(36 - 10 * t)
            g = int(39 - 10 * t)
            b = int(46 - 11 * t)
            pixels.append((r, g, b, 255))
    return pixels


def make_rail_dark(width, height):
    pixels = []
    for y in range(height):
        for x in range(width):
            if x >= width - 1:
                pixels.append((52, 57, 68, 255))
                continue
            t = y / max(1, height - 1)
            pixels.append((int(26 + 6 * t), int(28 + 6 * t), int(34 + 7 * t), 255))
    return pixels


def make_titlebar(width, height):
    """标题栏：左端一条高亮竖条 + 横向渐变，用来验证拉伸是否串色。"""
    pixels = []
    for y in range(height):
        for x in range(width):
            if x < 4:
                pixels.append((120, 170, 255, 255))
                continue
            if x < 8:
                pixels.append((40, 44, 52, 255))
                continue
            t = x / max(1, width - 1)
            r = int(30 + 20 * t)
            g = int(33 + 20 * t)
            b = int(40 + 24 * t)
            if y == height - 1:
                pixels.append((70, 76, 90, 255))
            else:
                pixels.append((r, g, b, 255))
    return pixels


def make_rail(width, height):
    """侧栏：竖向渐变 + 右边缘一条分隔线。"""
    pixels = []
    for y in range(height):
        for x in range(width):
            if x >= width - 1:
                pixels.append((60, 66, 78, 255))
                continue
            t = y / max(1, height - 1)
            pixels.append((int(34 + 8 * t), int(37 + 8 * t), int(44 + 10 * t),
                           255))
    return pixels


def main(argv):
    out_dir = argv[1] if len(argv) > 1 else "skin"
    style = "checker"
    if "--style" in argv:
        style = argv[argv.index("--style") + 1]
    os.makedirs(out_dir, exist_ok=True)

    inset = 24
    frame_size = 96
    if style == "dark":
        write_rgba(os.path.join(out_dir, "frame.png"), frame_size, frame_size,
                   make_frame_dark(frame_size, inset))
        write_rgba(os.path.join(out_dir, "titlebar.png"), 240, 36,
                   make_titlebar_dark(240, 36))
        write_rgba(os.path.join(out_dir, "rail.png"), 60, 120,
                   make_rail_dark(60, 120))
    else:
        write_rgba(os.path.join(out_dir, "frame.png"), frame_size, frame_size,
                   make_frame(frame_size, inset))
        write_rgba(os.path.join(out_dir, "titlebar.png"), 240, 36,
                   make_titlebar(240, 36))
        write_rgba(os.path.join(out_dir, "rail.png"), 60, 120,
                   make_rail(60, 120))

    ini = """# Grancypher 皮肤描述。
#
# 每个 [节] 对应一张图。节名是外壳认的名字，不能随便改：
#   frame     整窗边框（九宫格）
#   titlebar  标题栏背景
#   rail      左侧图标栏背景
#
# inset = 左,上,右,下，单位是**源图像像素**。
# 四角按原尺寸贴，四边只沿一个方向拉伸，中间平铺或拉伸。
# inset 全 0 表示整张拉伸。
#
# tile = 1 表示中间区域平铺（适合花纹），0 或不写表示拉伸。

[frame]
file = frame.png
inset = %d,%d,%d,%d
tile = 0

[titlebar]
file = titlebar.png
tile = 0

[rail]
file = rail.png
tile = 0
""" % (inset, inset, inset, inset)
    with open(os.path.join(out_dir, "skin.ini"), "w", encoding="utf-8") as f:
        f.write(ini)

    print("已生成测试皮肤 -> %s" % os.path.abspath(out_dir))
    for name in ("frame.png", "titlebar.png", "rail.png", "skin.ini"):
        path = os.path.join(out_dir, name)
        print("  %-14s %d 字节" % (name, os.path.getsize(path)))


if __name__ == "__main__":
    main(sys.argv)
