// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/mouse_shortcut.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <utility>

namespace grancypher {
namespace {

// Each shell owns a hook thread; callbacks run on that installing thread.
thread_local MouseShortcutListener* g_instance = nullptr;

std::string Trim(const std::string& text) {
  size_t begin = 0;
  while (begin < text.size() &&
         std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
    ++begin;
  }
  size_t end = text.size();
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
    --end;
  }
  return text.substr(begin, end - begin);
}

std::string Lower(std::string text) {
  for (char& c : text) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return text;
}

// 消息 → 鼠标键号（1..5）。不是按下/抬起消息返回 0。
int ButtonFromMessage(WPARAM message, DWORD mouse_data, bool* down) {
  *down = false;
  switch (message) {
    case WM_LBUTTONDOWN:
      *down = true;
      return 1;
    case WM_LBUTTONUP:
      return 1;
    case WM_RBUTTONDOWN:
      *down = true;
      return 2;
    case WM_RBUTTONUP:
      return 2;
    case WM_MBUTTONDOWN:
      *down = true;
      return 3;
    case WM_MBUTTONUP:
      return 3;
    case WM_XBUTTONDOWN:
      *down = true;
      [[fallthrough]];
    case WM_XBUTTONUP: {
      const WORD xbutton = HIWORD(mouse_data);
      if (xbutton == XBUTTON1) {
        return 4;
      }
      if (xbutton == XBUTTON2) {
        return 5;
      }
      return 0;
    }
    default:
      return 0;
  }
}

// 当前修饰键 + 鼠标键号 → "Ctrl+Alt+Shift+MouseN"。
std::string GestureFromState(int button) {
  std::string gesture;
  if ((::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) {
    gesture += "Ctrl+";
  }
  if ((::GetAsyncKeyState(VK_MENU) & 0x8000) != 0) {
    gesture += "Alt+";
  }
  if ((::GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) {
    gesture += "Shift+";
  }
  gesture += "Mouse";
  gesture += std::to_string(button);
  return gesture;
}

}  // namespace

std::string NormalizeMouseGesture(const std::string& gesture) {
  if (gesture.empty()) {
    return std::string();
  }
  std::vector<std::string> parts;
  size_t start = 0;
  while (start <= gesture.size()) {
    const size_t plus = gesture.find('+', start);
    const std::string part =
        Trim(gesture.substr(start, plus == std::string::npos
                                       ? std::string::npos
                                       : plus - start));
    if (!part.empty()) {
      parts.push_back(part);
    }
    if (plus == std::string::npos) {
      break;
    }
    start = plus + 1;
  }
  if (parts.empty()) {
    return std::string();
  }

  // 最后一段是鼠标键本身。
  std::string key;
  {
    std::string raw;
    for (char c : Lower(parts.back())) {
      if (c != ' ' && c != '\t') {
        raw += c;
      }
    }
    if (raw == "mouse1" || raw == "mousebutton1" || raw == "leftbutton") {
      key = "Mouse1";
    } else if (raw == "mouse2" || raw == "mousebutton2" ||
               raw == "rightbutton") {
      key = "Mouse2";
    } else if (raw == "mouse3" || raw == "mousebutton3" ||
               raw == "middlebutton") {
      key = "Mouse3";
    } else if (raw == "mouse4" || raw == "mousebutton4" ||
               raw == "xbutton1") {
      key = "Mouse4";
    } else if (raw == "mouse5" || raw == "mousebutton5" ||
               raw == "xbutton2") {
      key = "Mouse5";
    } else {
      return std::string();
    }
  }

  bool ctrl = false;
  bool alt = false;
  bool shift = false;
  for (size_t i = 0; i + 1 < parts.size(); ++i) {
    const std::string mod = Lower(parts[i]);
    if (mod == "ctrl" || mod == "control") {
      ctrl = true;
    } else if (mod == "alt") {
      alt = true;
    } else if (mod == "shift") {
      shift = true;
    } else {
      // Meta / Win 不在页面手势与全局热键的支持范围内。含它的绑定
      // 直接判为无效，避免把它悄悄降级成「无修饰键」。
      return std::string();
    }
  }

  std::string out;
  if (ctrl) {
    out += "Ctrl+";
  }
  if (alt) {
    out += "Alt+";
  }
  if (shift) {
    out += "Shift+";
  }
  out += key;
  return out;
}

bool IsMouseGesture(const std::string& gesture) {
  return !NormalizeMouseGesture(gesture).empty();
}

MouseShortcutListener::~MouseShortcutListener() {
  Stop();
}

bool MouseShortcutListener::Start(
    HWND root_window,
    HWND viewport,
    std::function<void(const std::string&)> on_pressed,
    std::string* error) {
  if (error != nullptr) {
    error->clear();
  }
  if (root_window == nullptr || viewport == nullptr) {
    if (error != nullptr) {
      *error = "窗口句柄为空";
    }
    return false;
  }
  if (thread_.joinable() || running_.load(std::memory_order_acquire)) {
    if (error != nullptr) {
      *error = "鼠标快捷键监听已在运行";
    }
    return false;
  }

  root_window_ = root_window;
  ::SetPropW(root_window_, L"GrancypherShortcutRoot", reinterpret_cast<HANDLE>(1));
  viewport_ = viewport;
  on_pressed_ = std::move(on_pressed);
  stopping_.store(false, std::memory_order_release);
  { std::lock_guard<std::mutex> lock(mutex_); consumed_.clear(); }

  std::promise<std::string> promise;
  std::future<std::string> future = promise.get_future();
  thread_ = std::thread(&MouseShortcutListener::ThreadMain, this,
                        std::move(promise));

  if (future.wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
    if (error != nullptr) {
      *error = "鼠标快捷键监听初始化超时";
    }
    Stop();
    return false;
  }
  const std::string startup_error = future.get();
  if (!startup_error.empty()) {
    if (error != nullptr) {
      *error = startup_error;
    }
    Stop();
    return false;
  }
  return true;
}

void MouseShortcutListener::Stop() {
  stopping_.store(true, std::memory_order_release);
  if (thread_id_ != 0) {
    ::PostThreadMessageW(thread_id_, WM_QUIT, 0, 0);
  }
  if (thread_.joinable()) {
    thread_.join();
  }
  if (root_window_) ::RemovePropW(root_window_, L"GrancypherShortcutRoot");
  thread_id_ = 0;
  hook_ = nullptr;
  running_.store(false, std::memory_order_release);

}

void MouseShortcutListener::SetBindings(
    const std::vector<std::string>& gestures) {
  std::set<std::string> next;
  for (const std::string& gesture : gestures) {
    const std::string normalized = NormalizeMouseGesture(gesture);
    if (!normalized.empty()) {
      next.insert(normalized);
    }
  }
  std::lock_guard<std::mutex> lock(mutex_);
  bindings_.swap(next);
}

void MouseShortcutListener::ThreadMain(std::promise<std::string> ready) {
  g_instance = this;
  thread_id_ = ::GetCurrentThreadId();
  // 先建消息队列：Stop() 的 WM_QUIT 才有地方落。
  MSG message;
  ::PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);

  hook_ = ::SetWindowsHookExW(WH_MOUSE_LL,
                              &MouseShortcutListener::HookProc,
                              ::GetModuleHandleW(nullptr), 0);
  if (hook_ == nullptr) {
    g_instance = nullptr;
    ready.set_value("SetWindowsHookEx 失败，错误码 " +
                    std::to_string(::GetLastError()));
    return;
  }

  running_.store(true, std::memory_order_release);
  ready.set_value(std::string());

  while (!stopping_.load(std::memory_order_acquire)) {
    const BOOL result = ::GetMessageW(&message, nullptr, 0, 0);
    if (result <= 0) {
      break;
    }
    ::TranslateMessage(&message);
    ::DispatchMessageW(&message);
  }

  g_instance = nullptr;
  ::UnhookWindowsHookEx(hook_);
  hook_ = nullptr;
  running_.store(false, std::memory_order_release);
}

LRESULT CALLBACK MouseShortcutListener::HookProc(int code,
                                                 WPARAM wparam,
                                                 LPARAM lparam) {
  if (code == HC_ACTION) {
    MouseShortcutListener* self =
        g_instance;
    if (self != nullptr &&
        !self->stopping_.load(std::memory_order_acquire)) {
      const auto* data = reinterpret_cast<const MSLLHOOKSTRUCT*>(lparam);
      if (data != nullptr) {
        bool swallow = false;
        if (self->HandleMessage(wparam, *data, &swallow) && swallow) {
          return 1;
        }
      }
    }
  }
  return ::CallNextHookEx(nullptr, code, wparam, lparam);
}

bool MouseShortcutListener::HandleMessage(WPARAM message,
                                          const MSLLHOOKSTRUCT& data,
                                          bool* swallow) {
  *swallow = false;
  bool down = false;
  const int button = ButtonFromMessage(message, data.mouseData, &down);
  if (button == 0) {
    return false;
  }

  if (!down) {
    // 没被我们吞过按下的抬起消息照常放行。
    std::lock_guard<std::mutex> lock(mutex_);
    if (consumed_.erase(button) != 0) {
      *swallow = true;
      return true;
    }
    return false;
  }

  // 仅当任一本程序游戏外壳位于前台时拦截。设置对话框在前台时这里直接
  // 放行，用户才能继续在设置里录制鼠标绑定。
  DWORD foreground_pid = 0;
  ::GetWindowThreadProcessId(::GetForegroundWindow(), &foreground_pid);
  if (foreground_pid != ::GetCurrentProcessId() ||
      !::GetPropW(::GetForegroundWindow(), L"GrancypherShortcutRoot")) {
    return false;
  }

  // 指针必须落在游戏区（视口的原生子窗口树）里。地址栏、竖栏、悬浮书签
  // 栏都是别的窗口，不受影响。
  const HWND hit = ::WindowFromPoint(data.pt);
  if (hit == nullptr ||
      !(hit == viewport_ || ::IsChild(viewport_, hit) != 0)) {
    return false;
  }

  bool page = false;
  for (HWND current = hit; current && current != viewport_; current = ::GetParent(current)) {
    wchar_t name[128]{};
    ::GetClassNameW(current, name, 128);
    if (std::wstring(name).starts_with(L"Chrome_")) { page = true; break; }
  }
  if (!page) return false;
  const std::string gesture = GestureFromState(button);
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (bindings_.find(gesture) == bindings_.end()) {
      return false;
    }
    consumed_.insert(button);
  }

  *swallow = true;
  if (on_pressed_) {
    on_pressed_(gesture);
  }
  return true;
}

}  // namespace grancypher
