// Copyright 2026 Grancypher. All rights reserved.
//
// 图标管理窗口（B6）。
//
// ===========================================================================
// 为什么从设置页搬出来
// ===========================================================================
//
// 侧栏图标是「工具区」自己的东西：勾掉哪个、谁排在前面，跟窗口材质、语言
// 这些全局选项不是一回事。旧版也是从工具区的「更多」菜单里打开一个独立
// 窗口，这里照做——菜单 →「图标管理…」。
//
// 数据仍然只有一份：`ToolOrder` / `NavigationOrder` / `HiddenTools`。
// 窗口中的修改暂存在草稿，保存成功后重排竖栏；取消或关闭会丢弃草稿。

#ifndef GRANCYPHER_HOST_ICON_MANAGER_H_
#define GRANCYPHER_HOST_ICON_MANAGER_H_

#include <functional>
#include <string>
#include <vector>

#include <ElaDialog.h>
#include <QString>

#include "grancypher/core/app_settings.h"

class QPaintEvent;
class QVBoxLayout;
class QWidget;
class ElaCheckBox;
class ElaIconButton;

namespace grancypher {

struct IconManagerCallbacks {
  // 写 settings.json。失败时把原因写进 |error|。
  std::function<bool(QString* error)> save_settings;
  // 重排竖栏（qt_main 的 apply_sidebar）。
  std::function<void()> apply;
};

class IconManagerWindow : public ElaDialog {
 public:
  IconManagerWindow(AppSettings* settings, IconManagerCallbacks callbacks,
                    QWidget* parent = nullptr);

  // 重新按 settings 建行。窗口每次打开都会调一次。
  void Reload();

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  struct Row {
    std::string id;
    ElaCheckBox* check = nullptr;
    ElaIconButton* up = nullptr;
    ElaIconButton* down = nullptr;
  };

  void BuildUi();
  void RebuildRows();
  void RebuildSection(SidebarSection section, QVBoxLayout* layout);
  void ToggleHidden(const std::string& id, bool hidden);
  // |delta| 为 -1 上移、+1 下移；只在本段内交换。
  void Move(const std::string& id, int delta);
  void Save();
  std::vector<std::string> NormalizedOrder(SidebarSection section) const;
  std::vector<std::string> KnownIds(SidebarSection section) const;
  bool IsHidden(const std::string& id) const;
  SidebarSection SectionOf(const std::string& id) const;
  void UpdateRowState();

  AppSettings* settings_ = nullptr;
  AppSettings* live_settings_ = nullptr;
  AppSettings draft_;
  IconManagerCallbacks callbacks_;
  QVBoxLayout* navigation_rows_ = nullptr;
  QVBoxLayout* bookmark_rows_ = nullptr;
  QVBoxLayout* tool_rows_ = nullptr;
  std::vector<Row> rows_;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_ICON_MANAGER_H_
