// Copyright 2026 Grancypher. All rights reserved.
//
// 外壳小对话框的统一基类。
//
// 新建书签、配置改名、图标选择、下载进度这些临时窗口也属于程序界面。
// 如果它们各用 ElaDialog 的 DialogBase 纯色底，切到 Mica 时只有大窗口
// 是材质，弹出的小窗会突然变成一块实色。这里把「参与统一表面模型」
// 收进一处：同一块 WindowBase 表面、同一材质模式、同一窗口透明度。

#ifndef GRANCYPHER_HOST_SHELL_DIALOG_H_
#define GRANCYPHER_HOST_SHELL_DIALOG_H_

#include <QtGui/QPaintEvent>
#include <QtGui/QPainter>

#include <ElaDialog.h>

#include "grancypher/host/native_backdrop_probe.h"
#include "grancypher/host/ui_surface.h"
#include "grancypher/host/window_opacity.h"

namespace grancypher {

class ShellDialog : public ElaDialog {
 public:
  explicit ShellDialog(QWidget* parent = nullptr) : ElaDialog(parent) {
    setWindowButtonFlags(ElaAppBarType::CloseButtonHint);
    setAppBarHeight(30);
    setProperty("GrancypherCustomFrame", true);
    setProperty("GrancypherShellWindow", true);
    EnsureShellBackdrop(this);
    TrackWindowOpacity(this);
    ApplyWindowOpacity(this, LastWindowOpacity());
  }

 protected:
  void paintEvent(QPaintEvent* event) override {
    QPainter painter(this);
    ui::PaintWindowBackdrop(painter, rect());
    // 不走 ElaDialog::paintEvent：它在 Normal 模式下会铺一层 DialogBase
    // 纯色，正好把表面和材质盖掉。
    QDialog::paintEvent(event);
  }
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_SHELL_DIALOG_H_
