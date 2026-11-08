// Copyright 2026 Grancypher. All rights reserved.
//
// 扩展侧边栏 / 弹窗页面的发现。
//
// ===========================================================================
// 为什么需要「猜」
// ===========================================================================
//
// Chrome 的侧边栏路径**可以只在运行时声明**：
//
//   chrome.sidePanel.setOptions({ tabId, path: 'src/views/sidePanel/main.html' })
//
// 这种情况下 manifest 里只有一个 `"sidePanel"` 权限，`side_panel` 段一个字
// 都没有。Tarou（真在用的 GBF 扩展）就是这样——所以只看 manifest 的
// `side_panel.default_path` 会得出「这个扩展没有侧边栏」的错误结论。
//
// 严格来说正确的做法是在扩展的 service worker 里跑一次
// `chrome.sidePanel.getOptions({tabId})`（实测能拿到运行时设置的 path，见
// docs/12）。但那需要 browser 级 CDP 的 attach + evaluate 往返，且必须在
// 工作线程上做——为一个「打开面板」的动作铺这条链路不值。这里退一步按
// 名字猜，配合右键菜单手动切换，够用且零依赖。
//
// ===========================================================================
// 打分规则
// ===========================================================================
//
// manifest 声明的 1000 分（声明了就不用猜）；
// 路径里出现 sidepanel / sidebar / panel 依次加分；
// popup 扣分（那是气泡，不是侧栏）；
// 层级越深越扣分（侧栏页面一般在 src/views/xxx/main.html 这一层）。

#ifndef GRANCYPHER_HOST_EXTENSION_PANEL_H_
#define GRANCYPHER_HOST_EXTENSION_PANEL_H_

#include <QList>
#include <QString>

namespace grancypher {

struct ExtensionPanelCandidate {
  QString path;                // 相对扩展根目录
  int score = 0;               // 越大越像侧边栏
  bool from_manifest = false;  // 来自 side_panel.default_path
};

// 一个扩展所有可能是侧边栏的 html，按分数降序。空列表 = 没找到。
QList<ExtensionPanelCandidate> ListExtensionPanelPages(const QString& folder);

// 最像侧边栏的那一个。空字符串 = 没找到。
QString FindExtensionPanelPage(const QString& folder);
bool IsTarouExtensionFolder(const QString& folder);
bool IsTarouPanelPage(const QString& path, const QString& query = QString());

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_EXTENSION_PANEL_H_
