// Copyright 2026 Grancypher. All rights reserved.
//
// 更新日志窗口。
//
// 两个入口共用同一份内容：版本更新后首次启动自动弹出，以及「关于
// Grancypher」里的「更新日志」按钮。自动弹出时带「下次更新前不再弹出」，
// 手动查看时不带——手动打开不改变下次是否弹出。

#ifndef GRANCYPHER_HOST_CHANGELOG_WINDOW_H_
#define GRANCYPHER_HOST_CHANGELOG_WINDOW_H_

class QWidget;

namespace grancypher {

// |offer_hide_until_next_update| 为 true 时显示「下次更新前不再弹出」。
// 返回 true 表示用户勾选并点了确定，调用方应把当前版本记为已读。
bool ShowChangelogWindow(QWidget* parent, bool offer_hide_until_next_update);

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_CHANGELOG_WINDOW_H_
