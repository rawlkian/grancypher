// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/kernel_content_inset.h"

namespace grancypher {
namespace {

// Chromium 的网页内容宿主窗口类名。这个名字从 2012 年前后一直没变过，
// 是 Chromium/Electron/CEF 共用的（CEF 的 OSR 之外模式也是它）。
constexpr wchar_t kRenderHostClass[] = L"Chrome_RenderWidgetHostHWND";

struct FindState {
  HWND best = nullptr;
  long long best_area = 0;
};

BOOL CALLBACK FindRenderHostProc(HWND child, LPARAM param) {
  auto* state = reinterpret_cast<FindState*>(param);

  wchar_t class_name[128] = {};
  if (::GetClassNameW(child, class_name, 128) == 0) {
    return TRUE;
  }
  if (::lstrcmpW(class_name, kRenderHostClass) != 0) {
    return TRUE;
  }
  if (!::IsWindowVisible(child)) {
    return TRUE;
  }

  RECT rect = {};
  if (!::GetWindowRect(child, &rect)) {
    return TRUE;
  }
  const long long width = static_cast<long long>(rect.right) - rect.left;
  const long long height = static_cast<long long>(rect.bottom) - rect.top;
  if (width <= 0 || height <= 0) {
    return TRUE;
  }

  // 一个内核窗口里可能有多个（比如 PDF 插件、开发者工具）。
  // 取面积最大的那个——那就是主内容区。
  const long long area = width * height;
  if (area > state->best_area) {
    state->best_area = area;
    state->best = child;
  }
  return TRUE;
}

}  // namespace

bool MeasureKernelContentInset(HWND kernel_window, KernelContentInset* inset) {
  if (inset == nullptr) {
    return false;
  }
  *inset = KernelContentInset();

  if (kernel_window == nullptr || !::IsWindow(kernel_window)) {
    return false;
  }

  FindState state;
  // EnumChildWindows 本身是递归的，会把孙窗口也遍历到。
  ::EnumChildWindows(kernel_window, &FindRenderHostProc,
                     reinterpret_cast<LPARAM>(&state));
  if (state.best == nullptr) {
    return false;
  }

  RECT window_rect = {};
  RECT content_rect = {};
  if (!::GetWindowRect(kernel_window, &window_rect)) {
    return false;
  }
  if (!::GetWindowRect(state.best, &content_rect)) {
    return false;
  }

  inset->left = static_cast<int>(content_rect.left - window_rect.left);
  inset->top = static_cast<int>(content_rect.top - window_rect.top);
  inset->right = static_cast<int>(window_rect.right - content_rect.right);
  inset->bottom = static_cast<int>(window_rect.bottom - content_rect.bottom);

  // 内容区比窗口还大说明量错了（窗口正在重建），当作没量到。
  if (inset->left < 0 || inset->top < 0 || inset->right < 0 ||
      inset->bottom < 0) {
    *inset = KernelContentInset();
    return false;
  }
  return true;
}

bool WaitForKernelContent(HWND kernel_window, int timeout_ms) {
  const ULONGLONG deadline =
      ::GetTickCount64() + static_cast<ULONGLONG>(timeout_ms);
  while (::GetTickCount64() < deadline) {
    MSG message = {};
    while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
      ::TranslateMessage(&message);
      ::DispatchMessageW(&message);
    }

    KernelContentInset inset;
    if (MeasureKernelContentInset(kernel_window, &inset)) {
      return true;
    }
    if (!::IsWindow(kernel_window)) {
      return false;
    }
    ::Sleep(30);
  }
  return false;
}

}  // namespace grancypher
