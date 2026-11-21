// Copyright 2026 Grancypher. All rights reserved.
//
// 鼠标快捷键（D2）：右键 / 中键 / Mouse4 / Mouse5（+ Ctrl/Alt/Shift）。
//
// ===========================================================================
// 为什么必须是低级钩子
// ===========================================================================
//
// 游戏区是 CEF 的原生子窗口，鼠标事件直接进渲染进程：
//   * Qt 的 mousePressEvent 收不到；
//   * CEF 的 CefClient 没有「鼠标按下前」回调（只有键盘的 OnPreKeyEvent）；
//   * Mouse4/Mouse5 在 Chromium 里默认映射成前进/后退，页面先把它吃掉。
//
// 所以和旧版 MouseShortcutListener.cs 一样，用 WH_MOUSE_LL 在系统输入链上
// 截。钩子跑在**独立线程**上（低层钩子要求安装者自己泵消息），回调里只做
// 三件事：查绑定表、判断指针是否在游戏区、把动作排队给 UI 线程。
//
// ===========================================================================
// 只拦「游戏区」
// ===========================================================================
//
// 旧版按浏览器 pane 的矩形命中；这里用 WindowFromPoint + IsChild(视口, 命中
// 窗口) 判断。好处是天然跨 DPI、窗口移动/缩放不用同步坐标，也不会把地址栏、
// 竖栏、悬浮书签栏上的点击当成游戏手势。
//
// 任一本程序游戏外壳在前台、指针命中本监听器的游戏区域时才拦。
// 每个外壳使用独立钩子线程；设置或其他对话框在前台时放行，便于录制绑定。
//
// 按下与抬起必须成对吞掉：只吞按下的话，页面会收到一个孤立的 WM_*BUTTONUP。

#ifndef GRANCYPHER_HOST_MOUSE_SHORTCUT_H_
#define GRANCYPHER_HOST_MOUSE_SHORTCUT_H_

#include <windows.h>

#include <atomic>
#include <functional>
#include <future>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace grancypher {

// 把手势串规范成 "Ctrl+Alt+Shift+MouseN"。
// 返回空串表示「不是鼠标手势」或含不支持的修饰键（Meta / Win）。
std::string NormalizeMouseGesture(const std::string& gesture);

// 规范化后是鼠标手势（Mouse1–Mouse5）则为 true。
bool IsMouseGesture(const std::string& gesture);

class MouseShortcutListener {
 public:
  MouseShortcutListener() = default;
  ~MouseShortcutListener();

  MouseShortcutListener(const MouseShortcutListener&) = delete;
  MouseShortcutListener& operator=(const MouseShortcutListener&) = delete;

  // |root_window|：注册的游戏外壳；|viewport|：包含所有窗格的游戏区，用来判断
  // 指针是否落在游戏里。|on_pressed| 在钩子线程上调用，**不能直接碰 Qt**，
  // 调用方应自行排队到 UI 线程。失败时返回 false 并写 |error|。
  bool Start(HWND root_window,
             HWND viewport,
             std::function<void(const std::string&)> on_pressed,
             std::string* error);

  void Stop();
  bool running() const { return running_.load(std::memory_order_acquire); }

  // 当前生效的鼠标手势集合。传空表示全部解绑（钩子仍装着，但什么都不拦）。
  void SetBindings(const std::vector<std::string>& gestures);

 private:
  static LRESULT CALLBACK HookProc(int code, WPARAM wparam, LPARAM lparam);

  void ThreadMain(std::promise<std::string> ready);
  // 返回 true 表示这条消息由我们处理；|swallow| 为 true 时吞掉。
  bool HandleMessage(WPARAM message, const MSLLHOOKSTRUCT& data, bool* swallow);

  HWND root_window_ = nullptr;
  HWND viewport_ = nullptr;

  std::function<void(const std::string&)> on_pressed_;

  std::mutex mutex_;
  std::set<std::string> bindings_;
  // 已吞掉按下的按键。抬起消息要一起吞，否则页面收到孤立的 BUTTONUP。
  std::set<int> consumed_;

  std::atomic<bool> running_{false};
  std::atomic<bool> stopping_{false};
  std::thread thread_;
  DWORD thread_id_ = 0;
  HHOOK hook_ = nullptr;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_MOUSE_SHORTCUT_H_
