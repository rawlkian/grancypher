#include "grancypher/host/key_capture.h"

#include <QtCore/QString>
#include <QtGui/QFocusEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QKeySequence>
#include <QtGui/QMouseEvent>

namespace grancypher {
namespace {

// 只保留真正的「修饰键」四位，忽略 KeypadModifier 之类的杂项。
Qt::KeyboardModifiers KeepModifiers(Qt::KeyboardModifiers modifiers) {
  return modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier |
                      Qt::MetaModifier);
}

bool IsPureModifier(int key) {
  switch (key) {
    case Qt::Key_Control:
    case Qt::Key_Shift:
    case Qt::Key_Alt:
    case Qt::Key_Meta:
    case Qt::Key_AltGr:
    case Qt::Key_CapsLock:
    case Qt::Key_NumLock:
    case Qt::Key_ScrollLock:
    case Qt::Key_unknown:
      return true;
    default:
      return false;
  }
}

// 鼠标键 → 与 mouse_shortcut.cc 相同的规范手势串。空串表示这个键不可绑。
std::string MouseGestureString(Qt::MouseButton button,
                               Qt::KeyboardModifiers modifiers) {
  int number = 0;
  switch (button) {
    case Qt::LeftButton:
      number = 1;
      break;
    case Qt::RightButton:
      number = 2;
      break;
    case Qt::MiddleButton:
      number = 3;
      break;
    case Qt::BackButton:
      number = 4;
      break;
    case Qt::ForwardButton:
      number = 5;
      break;
    default:
      return std::string();
  }
  const Qt::KeyboardModifiers kept = KeepModifiers(modifiers);
  std::string gesture;
  if ((kept & Qt::ControlModifier) != 0) {
    gesture += "Ctrl+";
  }
  if ((kept & Qt::AltModifier) != 0) {
    gesture += "Alt+";
  }
  if ((kept & Qt::ShiftModifier) != 0) {
    gesture += "Shift+";
  }
  gesture += "Mouse";
  gesture += std::to_string(number);
  return gesture;
}

}  // namespace

KeyCapture::KeyCapture(QWidget* parent) : ElaPushButton(parent) {
  setFocusPolicy(Qt::StrongFocus);
  setBorderRadius(4);
  // ElaPushButton 的 sizeHint 不含左右内边距，中文会被裁（「未绑定」→「定」）。
  setMinimumWidth(150);
  RefreshText();
}

void KeyCapture::SetGesture(const std::string& gesture) {
  gesture_ = gesture;
  RefreshText();
}

void KeyCapture::SetChangedCallback(
    std::function<void(const std::string&)> callback) {
  on_changed_ = std::move(callback);
}

void KeyCapture::RefreshText() {
  if (capturing_) {
    setText(QString::fromUtf8("按下组合键或鼠标键…"));
    return;
  }
  if (gesture_.empty()) {
    setText(QString::fromUtf8("未绑定"));
    return;
  }
  setText(QString::fromStdString(gesture_));
}

void KeyCapture::BeginCapture() {
  capturing_ = true;
  RefreshText();
  setFocus(Qt::MouseFocusReason);
}

void KeyCapture::Commit(const std::string& gesture) {
  capturing_ = false;
  gesture_ = gesture;
  RefreshText();
  if (on_changed_) {
    on_changed_(gesture_);
  }
}

void KeyCapture::keyPressEvent(QKeyEvent* event) {
  if (!capturing_) {
    ElaPushButton::keyPressEvent(event);
    return;
  }
  // 长按会自动重复，不去重的话组合键会被连绑好几次。
  if (event->isAutoRepeat()) {
    event->accept();
    return;
  }

  const int key = event->key();
  if (IsPureModifier(key)) {
    // 只按了修饰键：什么都不改，等真正的键按下来。
    event->accept();
    return;
  }
  if (key == Qt::Key_Escape) {
    // Esc 是「放弃这次捕获」，不是「绑定成 Esc」。
    Commit(gesture_);
    clearFocus();
    event->accept();
    return;
  }
  if (key == Qt::Key_Backspace || key == Qt::Key_Delete) {
    // 这两个是「清空绑定」。
    Commit(std::string());
    clearFocus();
    event->accept();
    return;
  }

  const QKeyCombination combination(KeepModifiers(event->modifiers()),
                                    static_cast<Qt::Key>(key));
  const std::string gesture =
      QKeySequence(combination).toString(QKeySequence::PortableText).toStdString();
  Commit(gesture);
  clearFocus();
  event->accept();
}

void KeyCapture::mousePressEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton) {
    if (!capturing_) {
      // 第一次左键点击只是「进入捕获」，不把它本身记成 Mouse1。
      BeginCapture();
      event->accept();
      return;
    }
    // 捕获中再按左键：带修饰键才认（Ctrl+左键），否则留给控件本身。
    if (!allow_mouse_ || KeepModifiers(event->modifiers()) == Qt::NoModifier) {
      event->accept();
      return;
    }
    const std::string gesture =
        MouseGestureString(event->button(), event->modifiers());
    if (!gesture.empty()) {
      Commit(gesture);
      clearFocus();
    }
    event->accept();
    return;
  }

  if (capturing_ && allow_mouse_) {
    const std::string gesture =
        MouseGestureString(event->button(), event->modifiers());
    if (!gesture.empty()) {
      Commit(gesture);
      clearFocus();
      event->accept();
      return;
    }
  }
  if (capturing_) {
    // 老板键这类只收键盘的格子：鼠标点进来不该产生任何效果。
    event->accept();
    return;
  }
  ElaPushButton::mousePressEvent(event);
}

void KeyCapture::focusOutEvent(QFocusEvent* event) {
  ElaPushButton::focusOutEvent(event);
  if (capturing_) {
    // 焦点跑掉了就放弃这次捕获，别把控件一直挂在「按下组合键…」上。
    capturing_ = false;
    RefreshText();
  }
}

}  // namespace grancypher
