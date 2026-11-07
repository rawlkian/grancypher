// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/skin.h"

#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace grancypher {
namespace {

// WIC 的 CLSID / IID / 像素格式 GUID。
//
// mingw 的 wincodec.h 里这些都是 DEFINE_GUID 的**声明**，实际值在
// uuid.lib 里；而 zig 的 windowscodecs.def 不导出它们。为三个 GUID 多链
// 一个库不值得，本地定义（值与 Windows SDK 一致）。
const GUID kClsidWicImagingFactory = {
    0xcacaf262, 0x9370, 0x4615,
    {0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a}};
const GUID kIidWicImagingFactory = {
    0xec5ec8a9, 0xc395, 0x4314,
    {0x9c, 0x77, 0x54, 0xd7, 0xa9, 0x35, 0xff, 0x70}};
// 32bpp premultiplied BGRA——Direct2D 唯一接受的像素格式。
// 转成这个格式后，PNG 的透明通道由 Direct2D 直接做 alpha 混合，
// 圆角、阴影这些都不需要额外代码。
const GUID kGuidWicPixelFormat32bppPBGRA = {
    0x6fddc324, 0x4e03, 0x4bfe,
    {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x10}};

IWICImagingFactory* WicFactory() {
  static IWICImagingFactory* factory = nullptr;
  if (factory != nullptr) {
    return factory;
  }
  IWICImagingFactory* created = nullptr;
  const HRESULT hr = ::CoCreateInstance(
      kClsidWicImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
      kIidWicImagingFactory, reinterpret_cast<void**>(&created));
  if (FAILED(hr) || created == nullptr) {
    return nullptr;
  }
  factory = created;
  return factory;
}

std::string HResultText(const char* what, HRESULT hr) {
  char buffer[128] = {};
  std::snprintf(buffer, sizeof(buffer), "%s 失败 (hr=0x%08lX)", what,
                static_cast<unsigned long>(hr));
  return std::string(buffer);
}

// 解码一张 PNG（或任何 WIC 支持的格式）成 Direct2D 位图。
bool LoadImageFile(ID2D1RenderTarget* target,
                   const std::wstring& path,
                   SkinBitmap* out,
                   std::string* error) {
  out->bitmap = nullptr;
  out->width = 0;
  out->height = 0;

  IWICImagingFactory* factory = WicFactory();
  if (factory == nullptr) {
    *error = "WIC 工厂创建失败（COM 是否初始化？）";
    return false;
  }

  IWICBitmapDecoder* decoder = nullptr;
  HRESULT hr = factory->CreateDecoderFromFilename(
      path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
      &decoder);
  if (FAILED(hr)) {
    *error = HResultText("打开图片", hr);
    return false;
  }

  IWICBitmapFrameDecode* frame = nullptr;
  hr = decoder->GetFrame(0, &frame);
  if (FAILED(hr)) {
    decoder->Release();
    *error = HResultText("读取图像帧", hr);
    return false;
  }

  IWICFormatConverter* converter = nullptr;
  hr = factory->CreateFormatConverter(&converter);
  if (SUCCEEDED(hr)) {
    hr = converter->Initialize(frame, kGuidWicPixelFormat32bppPBGRA,
                               WICBitmapDitherTypeNone, nullptr, 0.0,
                               WICBitmapPaletteTypeCustom);
  }
  if (FAILED(hr)) {
    frame->Release();
    decoder->Release();
    *error = HResultText("转换像素格式", hr);
    return false;
  }

  // 显式把位图 DPI 定成 96。
  //
  // 这一步是**必须的**，不是保险：CreateBitmapFromWicBitmap 传 nullptr 时，
  // 位图 DPI 取自 WIC 源图（PNG 通常没写 pHYs，就是 96），而不是渲染目标的
  // 120。于是位图的「DIP 尺寸 == 像素尺寸」，DrawBitmap 的 sourceRectangle
  // 也就必须按像素给。
  //
  // 写死 96 让这条约定从「碰巧如此」变成「保证如此」，之后
  // DrawSkinNineSlice 里 src 用像素、dest 用 DIP 才不会错位。
  const D2D1_BITMAP_PROPERTIES properties = D2D1::BitmapProperties(
      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                        D2D1_ALPHA_MODE_PREMULTIPLIED),
      96.0f, 96.0f);

  hr = target->CreateBitmapFromWicBitmap(converter, &properties, &out->bitmap);
  if (SUCCEEDED(hr)) {
    UINT width = 0;
    UINT height = 0;
    if (SUCCEEDED(converter->GetSize(&width, &height))) {
      out->width = static_cast<int>(width);
      out->height = static_cast<int>(height);
    }
  }
  converter->Release();
  frame->Release();
  decoder->Release();

  if (FAILED(hr) || out->bitmap == nullptr) {
    *error = HResultText("创建 D2D 位图", hr);
    return false;
  }
  return true;
}

// 读整个文件成 std::string（UTF-8 / ASCII 都行，ini 里不会有中文以外的花样）。
bool ReadWholeFile(const std::wstring& path, std::string* out) {
  HANDLE file = ::CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return false;
  }
  LARGE_INTEGER size = {};
  if (!::GetFileSizeEx(file, &size) || size.QuadPart <= 0 ||
      size.QuadPart > (1 << 20)) {
    ::CloseHandle(file);
    return false;
  }
  out->assign(static_cast<size_t>(size.QuadPart), '\0');
  DWORD read = 0;
  const BOOL ok = ::ReadFile(file, out->data(),
                             static_cast<DWORD>(out->size()), &read, nullptr);
  ::CloseHandle(file);
  if (!ok) {
    return false;
  }
  out->resize(read);
  return true;
}

std::string Trim(const std::string& text) {
  size_t begin = 0;
  size_t end = text.size();
  while (begin < end && (text[begin] == ' ' || text[begin] == '\t' ||
                         text[begin] == '\r' || text[begin] == '\n')) {
    ++begin;
  }
  while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' ||
                         text[end - 1] == '\r' || text[end - 1] == '\n')) {
    --end;
  }
  return text.substr(begin, end - begin);
}

std::string Lower(const std::string& text) {
  std::string out = text;
  for (char& ch : out) {
    if (ch >= 'A' && ch <= 'Z') {
      ch = static_cast<char>(ch - 'A' + 'a');
    }
  }
  return out;
}

std::wstring Widen(const std::string& text) {
  if (text.empty()) {
    return std::wstring();
  }
  const int needed = ::MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                           static_cast<int>(text.size()),
                                           nullptr, 0);
  if (needed <= 0) {
    return std::wstring();
  }
  std::wstring out(static_cast<size_t>(needed), L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        out.data(), needed);
  return out;
}

// "24,24,24,24" -> {24,24,24,24}
bool ParseInsets(const std::string& text, NineSliceInsets* out) {
  int values[4] = {0, 0, 0, 0};
  int index = 0;
  size_t cursor = 0;
  while (cursor < text.size() && index < 4) {
    while (cursor < text.size() &&
           (text[cursor] == ' ' || text[cursor] == ',')) {
      ++cursor;
    }
    if (cursor >= text.size()) {
      break;
    }
    int value = 0;
    bool digits = false;
    while (cursor < text.size() && text[cursor] >= '0' && text[cursor] <= '9') {
      value = value * 10 + (text[cursor] - '0');
      digits = true;
      ++cursor;
    }
    if (!digits) {
      return false;
    }
    values[index++] = value;
  }
  if (index != 4) {
    return false;
  }
  out->left = values[0];
  out->top = values[1];
  out->right = values[2];
  out->bottom = values[3];
  return true;
}

// 读恰好 |count| 个非负整数，逗号或空格分隔。
bool ParseInts(const std::string& text, int count, int* out) {
  int index = 0;
  size_t cursor = 0;
  while (cursor < text.size() && index < count) {
    while (cursor < text.size() &&
           (text[cursor] == ' ' || text[cursor] == ',')) {
      ++cursor;
    }
    if (cursor >= text.size()) {
      break;
    }
    int value = 0;
    bool digits = false;
    while (cursor < text.size() && text[cursor] >= '0' && text[cursor] <= '9') {
      value = value * 10 + (text[cursor] - '0');
      digits = true;
      ++cursor;
    }
    if (!digits) {
      return false;
    }
    out[index++] = value;
  }
  return index == count;
}

bool ParseIni(const std::string& text, std::vector<SkinElement>* out) {
  SkinElement current;
  bool has_section = false;
  size_t cursor = 0;
  while (cursor <= text.size()) {
    const size_t line_end = text.find('\n', cursor);
    const std::string raw =
        text.substr(cursor, line_end == std::string::npos
                                ? std::string::npos
                                : line_end - cursor);
    cursor = (line_end == std::string::npos) ? text.size() + 1 : line_end + 1;

    const std::string line = Trim(raw);
    if (line.empty() || line[0] == '#' || line[0] == ';') {
      continue;
    }

    if (line.front() == '[' && line.back() == ']') {
      if (has_section && !current.file_name.empty()) {
        out->push_back(current);
      }
      current = SkinElement();
      current.name = Trim(line.substr(1, line.size() - 2));
      has_section = !current.name.empty();
      continue;
    }

    const size_t equals = line.find('=');
    if (equals == std::string::npos || !has_section) {
      continue;
    }
    const std::string key = Lower(Trim(line.substr(0, equals)));
    const std::string value = Trim(line.substr(equals + 1));

    if (key == "file") {
      current.file_name = Widen(value);
    } else if (key == "inset") {
      ParseInsets(value, &current.inset);
    } else if (key == "tile") {
      current.tile = (value == "1" || Lower(value) == "true");
    } else if (key == "src") {
      // "x,y,w,h"，源图像素。
      int values[4] = {0, 0, 0, 0};
      if (ParseInts(value, 4, values)) {
        current.src_x = values[0];
        current.src_y = values[1];
        current.src_w = values[2];
        current.src_h = values[3];
      }
    } else if (key == "scale") {
      // 源图像素 / DIP。用 strtod 而不是 atof，至少能区分「解析失败」。
      const char* begin = value.c_str();
      char* end = nullptr;
      const double parsed = std::strtod(begin, &end);
      if (end != begin && parsed > 0.001) {
        current.scale = static_cast<float>(parsed);
      }
    }
  }
  if (has_section && !current.file_name.empty()) {
    out->push_back(current);
  }
  return !out->empty();
}

// 把源图的一块贴到 dest 的一块上。所有参数都是 DIP。
void Blit(ID2D1RenderTarget* target,
          ID2D1Bitmap* bitmap,
          float dest_x,
          float dest_y,
          float dest_w,
          float dest_h,
          float src_x,
          float src_y,
          float src_w,
          float src_h) {
  if (dest_w <= 0.0f || dest_h <= 0.0f || src_w <= 0.0f || src_h <= 0.0f) {
    return;
  }
  const D2D1_RECT_F dest = {dest_x, dest_y, dest_x + dest_w, dest_y + dest_h};
  const D2D1_RECT_F src = {src_x, src_y, src_x + src_w, src_y + src_h};
  target->DrawBitmap(bitmap, &dest, 1.0f,
                     D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &src);
}

}  // namespace

Skin::~Skin() {
  Release();
}

void Skin::ReleaseBitmaps() {
  for (SkinElement& element : elements_) {
    if (element.image.bitmap != nullptr) {
      element.image.bitmap->Release();
      element.image.bitmap = nullptr;
    }
    element.image.width = 0;
    element.image.height = 0;
  }
  has_bitmaps_ = false;
}

void Skin::Release() {
  ReleaseBitmaps();
  elements_.clear();
  loaded_ = false;
}

bool Skin::Load(const std::wstring& directory,
                ID2D1RenderTarget* target,
                std::string* error) {
  Release();
  if (target == nullptr) {
    *error = "渲染目标为空";
    return false;
  }

  directory_ = directory;
  std::wstring ini_path = directory;
  if (!ini_path.empty() && ini_path.back() != L'\\' && ini_path.back() != L'/') {
    ini_path.push_back(L'\\');
  }
  const std::wstring ini_file = ini_path + L"skin.ini";

  std::string text;
  if (!ReadWholeFile(ini_file, &text)) {
    *error = "没有找到 skin.ini";
    return false;
  }

  std::vector<SkinElement> parsed;
  if (!ParseIni(text, &parsed)) {
    *error = "skin.ini 里没有可用的元素";
    return false;
  }

  int loaded_count = 0;
  for (SkinElement& element : parsed) {
    const std::wstring path = ini_path + element.file_name;
    std::string image_error;
    if (LoadImageFile(target, path, &element.image, &image_error)) {
      ++loaded_count;
      elements_.push_back(element);
    }
  }

  if (loaded_count == 0) {
    *error = "skin.ini 里的图片一张都没解出来";
    Release();
    return false;
  }

  loaded_ = true;
  has_bitmaps_ = true;
  return true;
}

bool Skin::RecreateBitmaps(ID2D1RenderTarget* target, std::string* error) {
  if (!loaded_) {
    *error = "皮肤未加载";
    return false;
  }
  bool all_ok = true;
  std::wstring ini_path = directory_;
  if (!ini_path.empty() && ini_path.back() != L'\\' && ini_path.back() != L'/') {
    ini_path.push_back(L'\\');
  }
  for (SkinElement& element : elements_) {
    if (element.image.bitmap != nullptr) {
      element.image.bitmap->Release();
      element.image.bitmap = nullptr;
    }
    std::string image_error;
    if (!LoadImageFile(target, ini_path + element.file_name, &element.image,
                       &image_error)) {
      all_ok = false;
    }
  }
  if (!all_ok) {
    *error = "部分贴图重建失败";
  }
  has_bitmaps_ = all_ok;
  return all_ok;
}

const SkinElement* Skin::Find(const char* name) const {
  for (const SkinElement& element : elements_) {
    if (element.name == name) {
      return &element;
    }
  }
  return nullptr;
}

// ---------------------------------------------------------------------------
// 贴图绘制
// ---------------------------------------------------------------------------
//
// 坐标约定（踩过两次坑，写清楚免得再错）：
//
//   * 位图由 LoadImageFile 以 **DPI 96** 创建，所以位图的「DIP 尺寸 == 像素
//     尺寸」。DrawBitmap 的 sourceRectangle 因此**按像素给**。
//   * 渲染目标按窗口 DPI 设了 SetDpi(96*scale)，destinationRectangle 按
//     **DIP** 给。
//   * 换算系数是 `px_per_dip`：源图像素 / DIP。
//
// 老约定是「角永远占 N 个设备像素」，换算系数取窗口 DPI 缩放。那套适合
// 「一张小图标皮肤」，不适合整窗皮肤——125% DPI 下整个界面会按 1.25 倍
// 设备像素绘制，视觉上比设计稿小一圈。
//
// 现在改成 DPI 无关：`px_per_dip` 由皮肤自己给（2 倍图就是 2.0），
// 同一张图在 100% / 125% / 150% 下都占同样的 DIP，由 Direct2D 采样到设备
// 像素。老入口 DrawSkinNineSlice 保留，把 dpi_scale 当 px_per_dip 用。

namespace {

void BlitCropped(ID2D1RenderTarget* target,
                 ID2D1Bitmap* bitmap,
                 float dest_x,
                 float dest_y,
                 float dest_w,
                 float dest_h,
                 float src_x,
                 float src_y,
                 float src_w,
                 float src_h) {
  Blit(target, bitmap, dest_x, dest_y, dest_w, dest_h, src_x, src_y, src_w,
       src_h);
}

// 九宫格实现。src_* 是元素在源图上的矩形（像素），inset 是其中的边距。
void DrawNineSliceImpl(ID2D1RenderTarget* target,
                       ID2D1Bitmap* bitmap,
                       float src_x,
                       float src_y,
                       float src_w,
                       float src_h,
                       const NineSliceInsets& inset,
                       const D2D1_RECT_F& dest,
                       float px_per_dip,
                       bool tile_center) {
  const float k = px_per_dip > 0.01f ? px_per_dip : 1.0f;
  const float dest_w = dest.right - dest.left;
  const float dest_h = dest.bottom - dest.top;
  if (dest_w <= 0.0f || dest_h <= 0.0f || src_w <= 0.0f || src_h <= 0.0f) {
    return;
  }
  if (inset.empty()) {
    BlitCropped(target, bitmap, dest.left, dest.top, dest_w, dest_h, src_x,
                src_y, src_w, src_h);
    return;
  }

  // 源（像素）与目标（DIP）的四角尺寸。
  const float sl = static_cast<float>(inset.left);
  const float st = static_cast<float>(inset.top);
  const float sr = static_cast<float>(inset.right);
  const float sb = static_cast<float>(inset.bottom);

  const float dl = sl / k;
  const float dt = st / k;
  const float dr = sr / k;
  const float db = sb / k;

  // 排不开就退化成整张拉伸——宁可变形也不能不画。
  if (dl + dr > dest_w || dt + db > dest_h || sl + sr > src_w ||
      st + sb > src_h) {
    BlitCropped(target, bitmap, dest.left, dest.top, dest_w, dest_h, src_x,
                src_y, src_w, src_h);
    return;
  }

  const float mid_src_w = src_w - sl - sr;
  const float mid_src_h = src_h - st - sb;
  const float mid_dest_w = dest_w - dl - dr;
  const float mid_dest_h = dest_h - dt - db;

  const float x0 = dest.left;
  const float x1 = dest.left + dl;
  const float x2 = dest.right - dr;
  const float y0 = dest.top;
  const float y1 = dest.top + dt;
  const float y2 = dest.bottom - db;

  // 四角。
  BlitCropped(target, bitmap, x0, y0, dl, dt, src_x, src_y, sl, st);
  BlitCropped(target, bitmap, x2, y0, dr, dt, src_x + src_w - sr, src_y, sr, st);
  BlitCropped(target, bitmap, x0, y2, dl, db, src_x, src_y + src_h - sb, sl, sb);
  BlitCropped(target, bitmap, x2, y2, dr, db, src_x + src_w - sr,
              src_y + src_h - sb, sr, sb);

  // 四边：单轴拉伸。
  BlitCropped(target, bitmap, x1, y0, mid_dest_w, dt, src_x + sl, src_y,
              mid_src_w, st);
  BlitCropped(target, bitmap, x1, y2, mid_dest_w, db, src_x + sl,
              src_y + src_h - sb, mid_src_w, sb);
  BlitCropped(target, bitmap, x0, y1, dl, mid_dest_h, src_x, src_y + st, sl,
              mid_src_h);
  BlitCropped(target, bitmap, x2, y1, dr, mid_dest_h, src_x + src_w - sr,
              src_y + st, sr, mid_src_h);

  // 中间：拉伸或平铺。
  if (mid_dest_w <= 0.0f || mid_dest_h <= 0.0f) {
    return;
  }
  if (!tile_center) {
    BlitCropped(target, bitmap, x1, y1, mid_dest_w, mid_dest_h, src_x + sl,
                src_y + st, mid_src_w, mid_src_h);
    return;
  }

  // 平铺：目标每次前进「源块 DIP 尺寸」，最后一块按剩余宽度裁源矩形，
  // 避免边缘出现压缩变形。
  const float step_w = mid_src_w / k;
  const float step_h = mid_src_h / k;
  for (float y = 0.0f; y < mid_dest_h; y += step_h) {
    const float h = std::min(step_h, mid_dest_h - y);
    for (float x = 0.0f; x < mid_dest_w; x += step_w) {
      const float w = std::min(step_w, mid_dest_w - x);
      BlitCropped(target, bitmap, x1 + x, y1 + y, w, h, src_x + sl,
                  src_y + st, w * k, h * k);
    }
  }
}

}  // namespace

void DrawSkinStretched(ID2D1RenderTarget* target,
                       const SkinBitmap& image,
                       const D2D1_RECT_F& dest,
                       float dpi_scale) {
  (void)dpi_scale;  // 整张拉伸不需要换算：源给全图，目标就是 dest。
  if (!image.valid()) {
    return;
  }
  Blit(target, image.bitmap, dest.left, dest.top, dest.right - dest.left,
       dest.bottom - dest.top, 0.0f, 0.0f, static_cast<float>(image.width),
       static_cast<float>(image.height));
}

void DrawSkinNineSlice(ID2D1RenderTarget* target,
                       const SkinBitmap& image,
                       const NineSliceInsets& inset,
                       const D2D1_RECT_F& dest,
                       float dpi_scale,
                       bool tile_center) {
  if (!image.valid()) {
    return;
  }
  DrawNineSliceImpl(target, image.bitmap, 0.0f, 0.0f,
                    static_cast<float>(image.width),
                    static_cast<float>(image.height), inset, dest, dpi_scale,
                    tile_center);
}

void DrawSkinElement(ID2D1RenderTarget* target,
                     const SkinElement& element,
                     const D2D1_RECT_F& dest,
                     bool tile_center) {
  if (!element.image.valid()) {
    return;
  }
  DrawNineSliceImpl(target, element.image.bitmap,
                    static_cast<float>(element.src_x),
                    static_cast<float>(element.src_y),
                    static_cast<float>(element.source_width()),
                    static_cast<float>(element.source_height()), element.inset,
                    dest, element.scale, tile_center);
}

void DrawSkinElementNatural(ID2D1RenderTarget* target,
                            const SkinElement& element,
                            float left,
                            float top) {
  if (!element.image.valid()) {
    return;
  }
  const float w = element.dip_width();
  const float h = element.dip_height();
  if (w <= 0.0f || h <= 0.0f) {
    return;
  }
  BlitCropped(target, element.image.bitmap, left, top, w, h,
              static_cast<float>(element.src_x),
              static_cast<float>(element.src_y),
              static_cast<float>(element.source_width()),
              static_cast<float>(element.source_height()));
}

}  // namespace grancypher
