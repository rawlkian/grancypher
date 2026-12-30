// Copyright 2026 Grancypher. All rights reserved.
//
// 侧栏「扩展管理」按钮的弹出面板。
//
// 不再用普通 QMenu 拼 QWidgetAction：主菜单那套 QSS 只能把外壳涂成白底
// 方框，品牌头、行内两行文字和固定状态都做不出扩展管理页的层次。这里单独
// 画一个圆角浮层，沿用管理页的侧栏结构（品牌、已安装列表、底部操作），
// 让侧栏入口和管理窗口看起来是同一套界面。

#ifndef GRANCYPHER_HOST_EXTENSION_MENU_H_
#define GRANCYPHER_HOST_EXTENSION_MENU_H_

#include <functional>
#include <vector>

#include <QtCore/QPoint>
#include <QtCore/QString>
#include <QtWidgets/QWidget>

class QKeyEvent;
class QHideEvent;
class QMenu;
class QPaintEvent;
class QShowEvent;

namespace grancypher {

struct ExtensionMenuEntry {
  QString folder;
  QString id;
  QString name;
  QString version;
  QString icon_path;
  QString popup_path;
  bool pinned = true;
  bool enabled = true;
};

struct ExtensionMenuCallbacks {
  std::function<void(const ExtensionMenuEntry&)> launch;
  std::function<void(const ExtensionMenuEntry&, bool pinned)> pin_changed;
  std::function<void(const QString&)> manage_extension;
  std::function<void()> manage;
};

// Host-owned actions shared by the rail button and the extension list.
QMenu* CreateExtensionActionMenu(QWidget* parent, const QString& folder,
                                 const QString& name, const QString& version,
                                 std::function<void(const QString&)> manage,
                                 std::function<void()> before_action = {});

class ExtensionMenuRow;

class ExtensionCollectionMenu : public QWidget {
 public:
  static constexpr int kWidth = 300;

  ExtensionCollectionMenu(std::vector<ExtensionMenuEntry> entries,
                          ExtensionMenuCallbacks callbacks,
                          QWidget* parent = nullptr);

 protected:
  void hideEvent(QHideEvent* event) override;
  void paintEvent(QPaintEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void showEvent(QShowEvent* event) override;

 private:
  void ApplyTheme();
  void ToggleMore(ExtensionMenuRow* row);
  QMenu* more_menu_ = nullptr;
  ExtensionMenuRow* more_row_ = nullptr;
  ExtensionMenuCallbacks callbacks_;
  std::vector<ExtensionMenuRow*> rows_;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_EXTENSION_MENU_H_
