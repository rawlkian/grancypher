// Copyright 2026 Grancypher. All rights reserved.
//
// 按键捕获控件。
//
// ===========================================================================
// 为什么不用 ElaKeyBinder
// ===========================================================================
//
// ElaKeyBinder（Development/ElaKeyBinderContainer.cpp）处理 KeyPress 时是
// **覆盖**而不是累加：
//
//     case Qt::Key_Control: _pBinderKeyText = "Ctrl"; break;
//     case Qt::Key_Shift:   _pBinderKeyText = "Shift"; break;
//     default: _pBinderKeyText = QKeySequence(keyEvent->key()).toString(); break;
//
// 所以按住 Ctrl 再按 H，最后拿到的是 "H"，修饰键全丢。它只能绑单键。
//
// 旧版的快捷键默认值全是组合键（Ctrl+Left 之类），老板键更是必须用组合键
// ——单键的**全局**热键会把那个键从所有程序手里抢走。所以自己做一个。
//
// ===========================================================================
// 输出格式
// ===========================================================================
//
// 用 `QKeySequence::PortableText`（"Ctrl+Alt+H"、"Meta+H"），和旧版
// settings.json 里存的一致。cef_host.cc 的 GestureFromKeyEvent 按同一套
// 规则拼字符串，两边必须对齐才能匹配上。
//
// 注意 Windows 键在 PortableText 里叫 **Meta**，而页面内的手势解析只认
// Ctrl / Alt / Shift，所以含 Meta 的绑定只在窗口内有焦点时有效。

#ifndef GRANCYPHER_HOST_KEY_CAPTURE_H_
#define GRANCYPHER_HOST_KEY_CAPTURE_H_

#include <functional>
#include <string>

#include <ElaPushButton.h>

namespace grancypher {

class KeyCapture : public ElaPushButton {
 public:
  explicit KeyCapture(QWidget* parent = nullptr);

  void SetGesture(const std::string& gesture);
  const std::string& gesture() const { return gesture_; }

  // 用户改完（按下组合键 / 清空）时回调，参数是新的手势串（可能是空串）。
  void SetChangedCallback(std::function<void(const std::string&)> callback);

  // 是否允许录鼠标键（右键 / 中键 / Mouse4 / Mouse5）。老板键只能走键盘
  // ——全局热键 API 没有鼠标。
  void SetAllowMouse(bool allow) { allow_mouse_ = allow; }

  // 是否正在等待按键。外层可以据此提示「再按一次 Esc 退出」之类。
  bool capturing() const { return capturing_; }

 protected:
  void keyPressEvent(QKeyEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void focusOutEvent(QFocusEvent* event) override;

 private:
  void RefreshText();
  void BeginCapture();
  void Commit(const std::string& gesture);

  std::string gesture_;
  bool capturing_ = false;
  bool allow_mouse_ = true;
  std::function<void(const std::string&)> on_changed_;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_KEY_CAPTURE_H_
