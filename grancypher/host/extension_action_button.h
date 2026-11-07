// Copyright 2026 Grancypher. All rights reserved.
//
// 侧栏里的扩展图标按钮。
//
// 和普通工具按钮的区别只有两点：图标来自扩展（可以随时被
// `chrome.action.setIcon` 换掉），右上角要压一个角标。ElaIconButton 的
// `setPixmap` 会把图片铺满整个按钮（还裁成圆形），放进 34px 的竖栏里要么
// 糊、要么顶边，所以这里不让基类画 pixmap，只借它的 hover 底色和主题色，
// 图标与角标都在 paintEvent 里按像素尺寸画。
//
// 旧版把扩展按钮放在 `_toolButtons["extension:" + id]`，也就是竖栏工具段
// （MainWindow.Tools.cs）；地址栏只做导航和网址。新版对齐这个位置，见
// docs/10-rewrite-status.md 的 F4 节。

#ifndef GRANCYPHER_HOST_EXTENSION_ACTION_BUTTON_H_
#define GRANCYPHER_HOST_EXTENSION_ACTION_BUTTON_H_

#include <QtCore/QString>
#include <QtGui/QColor>
#include <QtGui/QPixmap>

#include <ElaIconButton.h>

class QResizeEvent;

namespace grancypher {

class ExtensionActionButton : public ElaIconButton {
 public:
  ExtensionActionButton(int button_size, int icon_size,
                        QWidget* parent = nullptr);

  // manifest 里的静态图标。空 pixmap 时退回首字。
  void SetActionIcon(const QPixmap& icon);
  // 没有图标时画的首字（扩展名第一个字符）。
  void SetFallbackText(const QString& text);
  // 角标。|text| 为空表示清除。
  void SetBadge(const QString& text, const QColor& background);

 protected:
  void paintEvent(QPaintEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;

 private:
  int icon_size_ = 16;
  QPixmap icon_;
  QString fallback_;
  QString badge_text_;
  QColor badge_color_ = QColor(229, 57, 53);
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_EXTENSION_ACTION_BUTTON_H_
