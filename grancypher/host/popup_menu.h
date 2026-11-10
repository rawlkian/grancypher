// Copyright 2026 Grancypher. All rights reserved.
//
// 全外壳统一的弹出菜单外观。
//
// 为什么不用 ElaMenu：外壳的主菜单从一开始就用普通 QMenu + 样式表
// （ElaMenu 的投影偏移和展开动画在这里不合适）。书签、地址栏选项等弹出的
// 菜单如果各用 ElaMenu，字体、行高、圆角都和主菜单对不上。这里把主菜单
// 那套皮肤抽成一处，所有 popup 菜单共用，主题切换时一起刷新。

#ifndef GRANCYPHER_HOST_POPUP_MENU_H_
#define GRANCYPHER_HOST_POPUP_MENU_H_

#include <QtCore/QString>
#include <QtWidgets/QMenu>

#include <ElaTheme.h>

#include "grancypher/host/ui_surface.h"

namespace grancypher {
namespace ui {

inline void PolishPopupMenu(QMenu* popup, bool compact_bookmarks = false) {
  popup->setWindowFlags(Qt::Popup | Qt::FramelessWindowHint |
                        Qt::NoDropShadowWindowHint);
  popup->setAttribute(Qt::WA_TranslucentBackground);
  popup->setMinimumWidth(180);
  const auto colors = [popup, compact_bookmarks] {
    // 选中色从当前强调色派生；以前写死一对浅蓝 / 深蓝，换成别的强调色
    // 后菜单还是蓝的。
    QColor selected = Role(ElaThemeType::PrimaryNormal);
    selected.setAlpha(Dark() ? 72 : 48);
    popup->setStyleSheet(
        QStringLiteral(
            "QMenu { background: %1; color: %2; border: 1px solid %3; "
            "border-radius: 8px; padding: 5px; "
            "font-family: 'Microsoft YaHei UI'; font-size: 13px; }"
            "QMenu::item { padding: 7px 16px 7px %6px; margin: 1px 2px; "
            "border-radius: 4px; }"
            "QMenu::item:selected { background: %4; }"
            "QMenu::item:disabled { color: %5; }"
            "QMenu::separator { height: 1px; background: %3; "
            "margin: 4px 12px; }")
            .arg(Role(ElaThemeType::PopupBase).name(),
                 Role(ElaThemeType::BasicText).name(),
                 Role(ElaThemeType::PopupBorder).name(),
                 selected.name(QColor::HexArgb),
                 Role(ElaThemeType::BasicTextDisable).name(),
                 compact_bookmarks ? QStringLiteral("8") : QStringLiteral("16"))
        + (compact_bookmarks
               ? QStringLiteral("QMenu::icon { subcontrol-origin: content; "
                                "subcontrol-position: center left; }")
               : QString()));
  };
  colors();
  AttachAccentChangedHook(popup, colors);
  QObject::connect(popup, &QMenu::aboutToShow, popup, colors);
  QObject::connect(eTheme, &ElaTheme::themeModeChanged, popup,
                   [colors] { colors(); });
}

}  // namespace ui
}  // namespace grancypher

#endif  // GRANCYPHER_HOST_POPUP_MENU_H_
