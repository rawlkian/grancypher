#include "grancypher/host/global_hotkey.h"

#include <atomic>

#include <QtCore/QString>
#include <QtGui/QKeySequence>


namespace grancypher {
namespace {

// RegisterHotKey 的 id 只在**线程内**唯一。快捷键列表允许多条老板键，
// 所以每个实例在注册时领一个新的 id，不能共用固定值——共用时第二次
// RegisterHotKey 会直接失败（ERROR_HOTKEY_ALREADY_REGISTERED）。
int NextHotkeyId() {
  static std::atomic<int> next{0xB055};
  return next.fetch_add(1);
}

// Qt::Key → Win32 虚拟键码。
//
// 字母、数字、空格这三个区间 Qt 和 Win32 完全一致（Qt::Key_A == VK_A == 0x41），
// 其余都要映射。不认识的键直接判失败——宁可不注册，也别注册成别的键。
bool VirtualKeyOf(int key, UINT* out) {
  if (key >= Qt::Key_A && key <= Qt::Key_Z) {
    *out = static_cast<UINT>(key);
    return true;
  }
  if (key >= Qt::Key_0 && key <= Qt::Key_9) {
    *out = static_cast<UINT>(key);
    return true;
  }
  if (key >= Qt::Key_F1 && key <= Qt::Key_F24) {
    *out = static_cast<UINT>(VK_F1 + (key - Qt::Key_F1));
    return true;
  }
  switch (key) {
    case Qt::Key_Space: *out = VK_SPACE; return true;
    case Qt::Key_Escape: *out = VK_ESCAPE; return true;
    case Qt::Key_Tab: *out = VK_TAB; return true;
    case Qt::Key_Backspace: *out = VK_BACK; return true;
    case Qt::Key_Return:
    case Qt::Key_Enter: *out = VK_RETURN; return true;
    case Qt::Key_Insert: *out = VK_INSERT; return true;
    case Qt::Key_Delete: *out = VK_DELETE; return true;
    case Qt::Key_Pause: *out = VK_PAUSE; return true;
    case Qt::Key_Print: *out = VK_SNAPSHOT; return true;
    case Qt::Key_Home: *out = VK_HOME; return true;
    case Qt::Key_End: *out = VK_END; return true;
    case Qt::Key_Left: *out = VK_LEFT; return true;
    case Qt::Key_Right: *out = VK_RIGHT; return true;
    case Qt::Key_Up: *out = VK_UP; return true;
    case Qt::Key_Down: *out = VK_DOWN; return true;
    case Qt::Key_PageUp: *out = VK_PRIOR; return true;
    case Qt::Key_PageDown: *out = VK_NEXT; return true;
    case Qt::Key_Comma: *out = VK_OEM_COMMA; return true;
    case Qt::Key_Period: *out = VK_OEM_PERIOD; return true;
    case Qt::Key_Minus: *out = VK_OEM_MINUS; return true;
    case Qt::Key_Equal: *out = VK_OEM_PLUS; return true;
    case Qt::Key_Slash: *out = VK_OEM_2; return true;
    case Qt::Key_Semicolon: *out = VK_OEM_1; return true;
    case Qt::Key_Apostrophe: *out = VK_OEM_7; return true;
    case Qt::Key_BracketLeft: *out = VK_OEM_4; return true;
    case Qt::Key_BracketRight: *out = VK_OEM_6; return true;
    case Qt::Key_Backslash: *out = VK_OEM_5; return true;
    case Qt::Key_QuoteLeft: *out = VK_OEM_3; return true;
    default: return false;
  }
}

}  // namespace

bool ParseHotkey(const std::string& gesture, UINT* modifiers, UINT* virtual_key) {
  if (gesture.empty() || modifiers == nullptr || virtual_key == nullptr) {
    return false;
  }
  const QKeySequence sequence(QString::fromStdString(gesture),
                              QKeySequence::PortableText);
  if (sequence.isEmpty() || sequence.count() < 1) {
    return false;
  }
  const QKeyCombination combination = sequence[0];
  UINT key = 0;
  if (!VirtualKeyOf(static_cast<int>(combination.key()), &key)) {
    return false;
  }
  const Qt::KeyboardModifiers flags = combination.keyboardModifiers();
  UINT mods = MOD_NOREPEAT;
  if (flags.testFlag(Qt::ControlModifier)) {
    mods |= MOD_CONTROL;
  }
  if (flags.testFlag(Qt::AltModifier)) {
    mods |= MOD_ALT;
  }
  if (flags.testFlag(Qt::ShiftModifier)) {
    mods |= MOD_SHIFT;
  }
  if (flags.testFlag(Qt::MetaModifier)) {
    mods |= MOD_WIN;
  }
  // 只有修饰键、没有主键的组合没法注册（RegisterHotKey 会失败并返回
  // ERROR_INVALID_HOTKEY），提前拦掉，报错更清楚。
  if ((mods & ~MOD_NOREPEAT) == 0) {
    return false;
  }
  *modifiers = mods;
  *virtual_key = key;
  return true;
}

GlobalHotkey::GlobalHotkey() = default;

GlobalHotkey::~GlobalHotkey() { Unregister(); }

bool GlobalHotkey::Register(HWND window, const std::string& gesture,
                            std::function<void()> callback,
                            std::string* error) {
  Unregister();
  if (gesture.empty()) {
    // 空 = 用户不想绑，不算失败。
    return true;
  }
  if (window == nullptr || !::IsWindow(window)) {
    if (error != nullptr) {
      *error = "窗口句柄无效";
    }
    return false;
  }
  UINT modifiers = 0;
  UINT virtual_key = 0;
  if (!ParseHotkey(gesture, &modifiers, &virtual_key)) {
    if (error != nullptr) {
      *error = "无法解析热键: " + gesture + "（需要至少一个修饰键 + 一个主键）";
    }
    return false;
  }
  const int id = NextHotkeyId();
  if (::RegisterHotKey(window, id, modifiers, virtual_key) == FALSE) {
    if (error != nullptr) {
      *error = "热键被别的程序占用: " + gesture + "（错误码 " +
               std::to_string(::GetLastError()) + "）";
    }
    return false;
  }
  window_ = window;
  id_ = id;
  callback_ = std::move(callback);
  return true;
}

void GlobalHotkey::Unregister() {
  if (id_ != 0) {
    ::UnregisterHotKey(window_, id_);
  }
  window_ = nullptr;
  id_ = 0;
  callback_ = nullptr;
}

bool GlobalHotkey::nativeEventFilter(const QByteArray& event_type,
                                    void* message,
                                    qintptr* result) {
  // Windows 上 Qt 会两种都发：窗口过程里的消息是 windows_generic_MSG，
  // 事件派发器自己取到的是 windows_dispatcher_MSG。都要接。
  if (event_type != "windows_generic_MSG" &&
      event_type != "windows_dispatcher_MSG") {
    return false;
  }
  MSG* msg = static_cast<MSG*>(message);
  if (msg == nullptr || msg->message != WM_HOTKEY || id_ == 0 ||
      static_cast<int>(msg->wParam) != id_) {
    return false;
  }
  if (callback_) {
    callback_();
  }
  if (result != nullptr) {
    *result = 0;
  }
  return true;
}

}  // namespace grancypher
