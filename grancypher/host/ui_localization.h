// Copyright 2026 Grancypher. All rights reserved.
//
// 把 core/localization 的词典套到 Qt 控件上（J5）。
//
// 做法与旧版 `LocalizationService.Apply` 同一思路：遍历控件树，把文本换成
// 目标语言，同时把「原文」记在控件上。下次切换语言时拿原文重新翻译，
// 不会出现「中文 → 英文 → 再切日文时拿到英文原文」的漂移。
//
// 列表/表格/树里的内容是用户数据（书签、配置、脚本），一律不动；只翻译
// 固定的标签、按钮、菜单项、窗口标题、输入框占位符、下拉项和标签页标题。

#ifndef GRANCYPHER_HOST_UI_LOCALIZATION_H_
#define GRANCYPHER_HOST_UI_LOCALIZATION_H_

#include <QString>

#include "grancypher/core/app_settings.h"

class QWidget;

namespace grancypher {

// 启动时调用一次：记住当前语言并安装 Show 事件过滤器，之后新建的窗口
// （设置、书签管理器、右键菜单、消息框）在显示前自动套用译文。
void InstallUiLocalization(AppLanguage language);

// 切换语言：更新全局语言并立刻重刷所有已存在的顶层窗口。
void SetUiLanguage(AppLanguage language);

AppLanguage UiLanguage();

// 给代码里的动态文案用（状态行、消息框正文等）。
QString Tr(const char* source);

// 对单个窗口/控件树套用当前语言（通常是 Show 事件触发）。
void ApplyUiLocalization(QWidget* root);

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_UI_LOCALIZATION_H_
