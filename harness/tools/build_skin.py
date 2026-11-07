"""把 Grancypher Minimal 素材包加工成外壳能直接用的皮肤。

输入：Grancypher_Minimal_Chromium_Skin.zip 解压出来的目录
输出：grancypher/host/skin/{*.png, skin.ini}

用法：
    python harness/tools/build_skin.py [--source DIR] [--out DIR]

=============================================================================
为什么只用 png@2x
=============================================================================

素材同时给了 1x 和 @2x（严格 2 倍）。外壳的渲染目标按窗口 DPI 设 SetDpi，
皮肤元素自己带 `scale`（源图像素 / DIP）。用 @2x + scale=2.0 时：

    100% DPI  → 1 纹素 : 2 设备像素（降采样，细线干净）
    125% DPI  → 1 纹素 : 1.6 设备像素
    200% DPI  → 1 纹素 : 1 设备像素（正好 1:1）

用 1x + scale=1.0 的话，125% / 150% 下都要放大，1px 描边会糊成 2px 灰边。
所以运行时只吃 @2x，1x 那份不拷。

=============================================================================
为什么外框的九宫格边距要覆盖素材给的数字
=============================================================================

`ninegrid_metrics.json` 里 window_frame 的 stretch 区间是 x [240,640] /
y [200,830]。那是给 880x1032 的设计画布算的：左边距 240、右边距 240。
外壳的窗口可以窄到 370 DIP（GBF 选「小」Size 时自动裁切会缩到这么窄），
240+240 = 480 直接放不下，九宫格会退化成「整张拉伸」——2px 描边被拉成
0.8px，四角圆角也没了。

外框本身很简单：2px 描边 + 1px 内高光 + 圆角 + 顶部 36px 标题栏条。
所以这里覆盖成小边距：左右下各 12px（保住圆角和描边），上 40px
（= 36 标题栏 + 4，保住标题栏条不被纵向压缩）。窄窗口下也不会崩。
"""

from __future__ import annotations

import argparse
import os
import shutil

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
DEFAULT_OUT = os.path.join(ROOT, "grancypher", "host", "skin")
DEFAULT_SOURCE = r"D:/tmp/gc-minimal"

# 输出全部用 @2x，scale = 源图像素 / DIP
SCALE = 2.0

# 元素表：(ini 节名, 源文件（不含扩展名）, 1x 九宫格边距 (l, t, r, b))
#
# 边距单位是 **1x 像素**，写进 ini 时乘 SCALE。全 0 表示整张画（图标、
# 菱形这类固定尺寸的东西）。
ELEMENTS = [
    # 外框。覆盖素材的 240/200 大边距，理由见文件头。
    ("frame", "window_frame", (12, 40, 12, 12)),
    # 标题栏底纹。外框里已经带了一条，这个是备用的独立部件。
    ("titlebar", "titlebar_background", (12, 6, 12, 6)),

    # 工具栏按钮：常态 / 悬停 / 选中。
    # 素材没给 toolbar_button_hover，借用 caption_button_hover——同一套浅蓝
    # 圆角，尺寸差几像素看不出来，比程序化叠一层白省事得多。
    ("toolbar_button", "toolbar_button", (10, 10, 10, 10)),
    ("toolbar_button_hover", "caption_button_hover", (10, 8, 10, 8)),
    ("toolbar_button_active", "bookmark_button_active", (12, 4, 12, 4)),

    # 窗口按钮（含悬停 / 关闭悬停）
    ("caption_button", "caption_button", (10, 8, 10, 8)),
    ("caption_button_hover", "caption_button_hover", (10, 8, 10, 8)),
    ("caption_close_hover", "caption_close_hover", (10, 8, 10, 8)),

    # 书签胶囊：常态 / 悬停 / 选中
    ("bookmark_button", "bookmark_button", (12, 4, 12, 4)),
    ("bookmark_button_hover", "bookmark_button_hover", (12, 4, 12, 4)),
    ("bookmark_button_active", "bookmark_button_active", (12, 4, 12, 4)),
    ("bookmark_bar", "bookmarkbar_background", (12, 4, 12, 4)),

    # 侧栏
    ("sidebar", "sidebar_background", (16, 16, 16, 16)),
    ("sidebar_section", "sidebar_section", (12, 12, 12, 12)),

    # 固定尺寸的小图
    ("diamond", "accent_diamond", (0, 0, 0, 0)),
    ("icon_back", "icon_back", (0, 0, 0, 0)),
    ("icon_forward", "icon_forward", (0, 0, 0, 0)),
    ("icon_refresh", "icon_refresh", (0, 0, 0, 0)),
    ("icon_home", "icon_home", (0, 0, 0, 0)),
    ("icon_star", "icon_star", (0, 0, 0, 0)),
    ("icon_bookmark", "icon_bookmark", (0, 0, 0, 0)),
    ("icon_sidebar", "icon_sidebar", (0, 0, 0, 0)),
    ("icon_more", "icon_more", (0, 0, 0, 0)),
    ("icon_plugins", "icon_plugins", (0, 0, 0, 0)),
    ("icon_settings", "icon_settings", (0, 0, 0, 0)),
    ("icon_menu", "icon_menu", (0, 0, 0, 0)),
    ("icon_minimize", "icon_minimize", (0, 0, 0, 0)),
    ("icon_maximize", "icon_maximize", (0, 0, 0, 0)),
    ("icon_close", "icon_close", (0, 0, 0, 0)),
]

HEADER = """# 由 harness/tools/build_skin.py 生成，不要手改。
# 素材：Grancypher Minimal（浅色极简，@2x）
# scale = 源图像素 / DIP。DIP 尺寸 = 图片像素 / scale。
# inset 单位是源图像素（@2x，= 1x 边距 x 2）。
"""


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", default=DEFAULT_SOURCE,
                        help="素材包解压目录（含 png@2x/）")
    parser.add_argument("--out", default=DEFAULT_OUT, help="输出目录")
    args = parser.parse_args()

    source = args.source
    out = args.out
    two_x = os.path.join(source, "png@2x")
    if not os.path.isdir(two_x):
        raise SystemExit(f"找不到 {two_x}")

    os.makedirs(out, exist_ok=True)
    # 整目录清掉再铺：素材换了之后必须让新版全部生效，不能留旧图。
    for name in os.listdir(out):
        path = os.path.join(out, name)
        if os.path.isfile(path):
            os.remove(path)

    lines = [HEADER]
    written = 0
    missing = []

    for name, source_name, inset in ELEMENTS:
        src = os.path.join(two_x, f"{source_name}@2x.png")
        if not os.path.isfile(src):
            missing.append(source_name)
            continue

        dst_name = f"{name}.png"
        shutil.copyfile(src, os.path.join(out, dst_name))

        left, top, right, bottom = (int(round(v * SCALE)) for v in inset)

        # 边距不能把图切没：两个方向之和必须小于图片尺寸，否则退化成整张拉伸。
        with Image.open(src) as image:
            width, height = image.size
        if left + right >= width or top + bottom >= height:
            left = top = right = bottom = 0

        lines.append(f"[{name}]")
        lines.append(f"file = {dst_name}")
        lines.append(f"scale = {SCALE}")
        if left or top or right or bottom:
            lines.append(f"inset = {left},{top},{right},{bottom}")
        lines.append("")
        written += 1

    with open(os.path.join(out, "skin.ini"), "w", encoding="utf-8") as handle:
        handle.write("\n".join(lines))

    print(f"输出 {written} 张图 + skin.ini → {out}")
    if missing:
        print("素材包缺少：" + ", ".join(missing))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
