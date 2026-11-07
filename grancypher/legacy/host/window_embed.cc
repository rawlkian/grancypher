// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/window_embed.h"

namespace grancypher {

namespace {

// 嵌入时要剥掉的样式：这些东西会让窗口坚持自己是个独立顶层窗口。
constexpr LONG kStyleToStrip = WS_POPUP | WS_CAPTION | WS_THICKFRAME |
                               WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX |
                               WS_BORDER | WS_DLGFRAME;

constexpr LONG kExStyleToStrip = WS_EX_APPWINDOW | WS_EX_WINDOWEDGE |
                                 WS_EX_CLIENTEDGE | WS_EX_DLGMODALFRAME |
                                 WS_EX_TOOLWINDOW;

// 嵌入后要保留的扩展样式：TOPMOST 由外壳统一管理，这里不碰。
constexpr LONG kExStyleToKeep = WS_EX_TOPMOST;

}  // namespace

bool EmbedExternalWindow(HWND child, HWND parent, const RECT& bounds,
                         std::string* error) {
  if (child == nullptr || !::IsWindow(child)) {
    if (error) {
      *error = "内核窗口句柄无效。";
    }
    return false;
  }
  if (parent == nullptr || !::IsWindow(parent)) {
    if (error) {
      *error = "外壳窗口句柄无效。";
    }
    return false;
  }

  // 1) 先改样式。必须在 SetParent 之前——顺序反了会留下一个
  //    "位置在父窗口内、但系统仍按顶层窗口调度" 的混合体。
  const LONG style = ::GetWindowLongPtrW(child, GWL_STYLE);
  ::SetWindowLongPtrW(child, GWL_STYLE,
                      (style & ~kStyleToStrip) | WS_CHILD | WS_VISIBLE);

  const LONG ex_style = ::GetWindowLongPtrW(child, GWL_EXSTYLE);
  ::SetWindowLongPtrW(child, GWL_EXSTYLE,
                      (ex_style & ~kExStyleToStrip) | kExStyleToKeep);

  // 2) 再换父窗口。
  if (::SetParent(child, parent) == nullptr) {
    const DWORD last_error = ::GetLastError();
    // SetParent 返回 nullptr 有两种情况：真失败，或者原来的父窗口就是
    // nullptr（顶层窗口）。用 GetLastError 区分。
    if (last_error != ERROR_SUCCESS) {
      if (error) {
        *error = "SetParent 失败（GetLastError=" +
                 std::to_string(last_error) + "）。";
      }
      return false;
    }
  }

  // 3) 定位并让样式生效。
  ::SetWindowPos(child, nullptr, bounds.left, bounds.top,
                 bounds.right - bounds.left, bounds.bottom - bounds.top,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED |
                     SWP_SHOWWINDOW);

  if (!::IsWindow(child)) {
    if (error) {
      *error = "嵌入过程中内核窗口被销毁。";
    }
    return false;
  }
  return true;
}

void UnembedExternalWindow(HWND child) {
  if (child == nullptr || !::IsWindow(child)) {
    return;
  }
  ::SetParent(child, nullptr);

  const LONG style = ::GetWindowLongPtrW(child, GWL_STYLE);
  ::SetWindowLongPtrW(child, GWL_STYLE, (style & ~WS_CHILD) | WS_POPUP);

  ::SetWindowPos(child, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                     SWP_FRAMECHANGED);
}

void LayoutEmbeddedWindow(HWND child, const RECT& bounds) {
  if (child == nullptr || !::IsWindow(child)) {
    return;
  }
  ::SetWindowPos(child, nullptr, bounds.left, bounds.top,
                 bounds.right - bounds.left, bounds.bottom - bounds.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

}  // namespace grancypher
