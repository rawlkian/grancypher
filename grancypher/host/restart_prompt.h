// Copyright 2026 Grancypher. All rights reserved.
//
// 「需要重启」提示框。
//
// 应用过需要重启才生效的设置（语言、代理、UA、硬件加速、图形后端、缓存
// 目录、进程名伪装）后弹出。用外壳自己的表面、卡片和按钮，不走系统消息框：
// 系统框在 Dusk 主题下是一块纯白底，按钮也是系统默认样式，和设置 / 关于
// 窗口放在一起像两个程序。

#ifndef GRANCYPHER_HOST_RESTART_PROMPT_H_
#define GRANCYPHER_HOST_RESTART_PROMPT_H_

#include <functional>

#include <QString>

class QDialog;
class QWidget;

namespace grancypher {

// 立即重启要做的事（启动带 --restart 的新实例）。失败时把原因写进
// |error| 并返回 false，对话框会留在原地显示原因。
using RestartLauncher = std::function<bool(QString* error)>;

// 异步显示提示框，不进入嵌套事件循环。completed 为 true 时新实例已启动，
// 调用方接着退出当前进程即可。
QDialog* ShowRestartPrompt(QWidget* parent, RestartLauncher restart,
                           std::function<void(bool)> completed);

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_RESTART_PROMPT_H_
