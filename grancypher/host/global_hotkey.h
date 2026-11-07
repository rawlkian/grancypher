// Copyright 2026 Grancypher. All rights reserved.
//
// 全局热键（老板键）。
//
// ===========================================================================
// 为什么不能用 Qt 的 QShortcut
// ===========================================================================
//
// QShortcut 只在**本进程有焦点**时生效。老板键的整个意义就是「游戏全屏、
// 焦点在别处的时候也能一键把窗口藏起来」，所以必须走 Win32 的
// RegisterHotKey——它由系统在全局范围匹配，命中后往注册窗口投 WM_HOTKEY。
//
// ===========================================================================
// 几个必须注意的点
// ===========================================================================
//
// 1. **必须带 MOD_NOREPEAT**。不带的话按住不放会连续投 WM_HOTKEY，
//    窗口就会疯狂隐藏/显示闪烁。
// 2. **注册会失败**。组合键已经被别的程序占了（微信、QQ、输入法都爱抢
//    Ctrl+Alt+字母），RegisterHotKey 返回 0。这时要如实报错，不能让用户
//    以为绑上了。
// 3. **窗口隐藏后仍然能收到**。WM_HOTKEY 是投给注册时指定的 HWND 的，
//    隐藏窗口照样收消息，所以「藏起来 → 再按一次恢复」这个循环是通的。
// 4. 手势串用 QKeySequence::PortableText（"Ctrl+Alt+H"），和 settings.json
//    里存的一致。Windows 键在 PortableText 里叫 **Meta**，要映射到 MOD_WIN。

#ifndef GRANCYPHER_HOST_GLOBAL_HOTKEY_H_
#define GRANCYPHER_HOST_GLOBAL_HOTKEY_H_

#include <windows.h>

#include <functional>
#include <string>

#include <QtCore/QAbstractNativeEventFilter>
#include <QtCore/QByteArray>

namespace grancypher {

// 把 "Ctrl+Alt+H" 这类手势串解析成 RegisterHotKey 的参数。
// 解析不出来（空串、只写了修饰键、不认识的键）返回 false。
bool ParseHotkey(const std::string& gesture, UINT* modifiers, UINT* virtual_key);

// 每个实例注册一个热键。快捷键列表允许多条老板键绑定，所以可以同时存在
// 多个实例；每个实例在注册时领一个线程内唯一的 id。
class GlobalHotkey : public QAbstractNativeEventFilter {
 public:
  GlobalHotkey();
  ~GlobalHotkey() override;

  // 注册到 |window| 上。|gesture| 为空表示解绑（返回 true）。
  // 失败时 |error| 里有可读原因，调用方应该打到日志里。
  bool Register(HWND window, const std::string& gesture,
                std::function<void()> callback, std::string* error);
  void Unregister();

  // QAbstractNativeEventFilter
  bool nativeEventFilter(const QByteArray& event_type, void* message,
                         qintptr* result) override;

 private:
  HWND window_ = nullptr;
  int id_ = 0;
  std::function<void()> callback_;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_GLOBAL_HOTKEY_H_
