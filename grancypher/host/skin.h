// Copyright 2026 Grancypher. All rights reserved.
//
// 皮肤贴图：把 PNG 解码成 Direct2D 位图，并按九宫格贴到窗口上。
//
// 为什么这条路可行（也就是「贴图渲染总行吧」的答案）：
//
//   * 窗口本身保持**矩形**，不搞 SetWindowRgn / 分层窗口 / OSR。
//     边框和标题栏的图片直接画在客户区里，四角、圆角、阴影全靠 PNG 的
//     透明像素表现。Direct2D 默认就做 premultiplied alpha 混合，
//     不需要任何额外处理。
//   * 于是「逐像素异形」这件事被降级成「在矩形窗口里贴一张带 alpha 的图」，
//     而后者不需要内核配合、不需要 OSR、不需要自编译 Chromium。
//
// 唯一必须做对的是**像素对齐**：
//
//   Direct2D 的 HwndRenderTarget 按窗口 DPI 设置了 SetDpi(96*scale)，
//   所有绘制坐标是 DIP。如果直接拿 DIP 尺寸贴位图，125% 缩放下
//   Direct2D 会做一次双线性采样，边框的 1px 描边和圆角会糊。
//   所以这里所有尺寸都记**源图像像素**，绘制时除以 scale 换算成 DIP，
//   让位图边缘正好落在设备像素网格上。
//
// 九宫格（nine-slice）是边框能适配任意窗口尺寸的关键：
// 四角保持原始像素尺寸不缩放，四边只沿一个方向拉伸，中间区域平铺或拉伸。
// 一张 200x200 的边框图就能套在 1360x900 的窗口上而不变形。

#ifndef GRANCYPHER_HOST_SKIN_H_
#define GRANCYPHER_HOST_SKIN_H_

#include <windows.h>

#include <d2d1.h>

#include <string>
#include <vector>

namespace grancypher {

// 九宫格边距，单位是**源图像像素**。
// 四个值之和必须小于图像宽/高，否则退化成整张拉伸。
struct NineSliceInsets {
  int left = 0;
  int top = 0;
  int right = 0;
  int bottom = 0;

  bool empty() const {
    return left == 0 && top == 0 && right == 0 && bottom == 0;
  }
};

// 一张贴图。尺寸记源图像像素，不是 DIP。
struct SkinBitmap {
  ID2D1Bitmap* bitmap = nullptr;
  int width = 0;
  int height = 0;

  bool valid() const { return bitmap != nullptr; }
};

// 一个皮肤元素。
struct SkinElement {
  std::string name;        // ini 里的节名，例如 "frame"
  std::wstring file_name;  // 相对皮肤目录的文件名
  SkinBitmap image;
  NineSliceInsets inset;   // 九宫格边距，**源图像素**
  bool tile = false;  // 中间区域是平铺(true)还是拉伸(false)

  // 源图裁剪区（源图像素）。宽或高为 0 表示用整张图。
  //
  // 为什么要这个：一张素材里常常有多个可用部件。最典型的是
  // `outer_frame_titlebar.png`——外框、标题栏底纹、标题文字块都在同一张图上，
  // 拆成三个元素比切成三个文件更好维护（只有一份像素数据）。
  int src_x = 0;
  int src_y = 0;
  int src_w = 0;
  int src_h = 0;

  // 源图像素 / DIP。**元素的 DIP 尺寸 = 图片像素 / scale**。
  //
  // 这个值取代了「按窗口 DPI 缩放」的老约定：皮肤现在是 DPI 无关的，
  // 同一张 2 倍图在 100% / 125% / 150% 下都占同样的 DIP，由 Direct2D
  // 负责采样到设备像素。老约定（角永远是 N 个设备像素）会让高 DPI 下
  // 整个界面变小，不适合做整窗皮肤。
  float scale = 1.0f;

  // 实际使用的源矩形（像素）。
  int source_width() const { return src_w > 0 ? src_w : image.width; }
  int source_height() const { return src_h > 0 ? src_h : image.height; }
  // 元素在 DIP 下的自然尺寸。
  float dip_width() const {
    return scale > 0.001f ? static_cast<float>(source_width()) / scale : 0.0f;
  }
  float dip_height() const {
    return scale > 0.001f ? static_cast<float>(source_height()) / scale : 0.0f;
  }
};

// 皮肤包。
//
// 目录约定（放在 exe 同级的 skin/ 下）：
//
//   skin/skin.ini
//   skin/frame.png
//   skin/titlebar.png
//   skin/rail.png
//
// skin.ini 格式（节名 + 键值，键名大小写不敏感）：
//
//   [frame]
//   file = frame.png
//   inset = 24,24,24,24
//
//   [titlebar]
//   file = titlebar.png
//   tile = 1
//
// 没有 skin.ini 或一张图都没解出来时 Load() 返回 false，
// 调用方应当回退到程序化绘制——外壳不能因为缺皮肤就开不起来。
class Skin {
 public:
  Skin() = default;
  ~Skin();

  Skin(const Skin&) = delete;
  Skin& operator=(const Skin&) = delete;

  bool Load(const std::wstring& directory, ID2D1RenderTarget* target,
            std::string* error);

  // Direct2D 设备资源丢失（D2DERR_RECREATE_TARGET）后重建位图。
  // 解码用的是同一批文件，不需要重新解析 ini。
  bool RecreateBitmaps(ID2D1RenderTarget* target, std::string* error);

  // 只释放位图，保留元素定义（文件名、inset 等）。
  // 设备丢失时用这个，之后可以 RecreateBitmaps 重建。
  void ReleaseBitmaps();

  void Release();

  bool loaded() const { return loaded_; }
  bool has_bitmaps() const { return has_bitmaps_; }
  const std::wstring& directory() const { return directory_; }

  // 找不到返回 nullptr。
  const SkinElement* Find(const char* name) const;

 private:
  std::wstring directory_;
  std::vector<SkinElement> elements_;
  bool loaded_ = false;
  bool has_bitmaps_ = false;
};

// 整张拉伸到 dest（DIP 坐标）。
void DrawSkinStretched(ID2D1RenderTarget* target,
                       const SkinBitmap& image,
                       const D2D1_RECT_F& dest,
                       float dpi_scale);

// 九宫格贴图。inset 为空时等价于 DrawSkinStretched。
// dest 用 DIP；四角尺寸 = inset 像素 / dpi_scale。
void DrawSkinNineSlice(ID2D1RenderTarget* target,
                       const SkinBitmap& image,
                       const NineSliceInsets& inset,
                       const D2D1_RECT_F& dest,
                       float dpi_scale,
                       bool tile_center);

// 按元素画：自动处理 src 裁剪与 scale，dest 用 DIP。
//
// 这是外壳实际用的入口。inset 为空时整张拉伸；dest 比自然尺寸大就拉伸中间，
// 小就压缩中间（四角/四边尺寸保持不变，除非放不下）。
void DrawSkinElement(ID2D1RenderTarget* target,
                     const SkinElement& element,
                     const D2D1_RECT_F& dest,
                     bool tile_center);

// 按元素的**自然尺寸**画（不做九宫格），左上角对齐 dest.left/top。
void DrawSkinElementNatural(ID2D1RenderTarget* target,
                            const SkinElement& element,
                            float left,
                            float top);

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_SKIN_H_
