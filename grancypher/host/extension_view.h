// Copyright 2026 Grancypher. All rights reserved.
//
// 扩展 UI 宿主：把扩展的 `popup.html` / `panel.html` 放进主窗口里的一个
// 原生子窗口。
//
// ===========================================================================
// 为什么必须自己做
// ===========================================================================
//
// Chrome 的 action 气泡和 side panel 都是**浏览器 UI**——由 browser 进程在
// 浏览器窗口里建一层 Views 界面。CEF 的 CHROME + `SetAsChild` 模式里我们只有
// 一个挂在外壳里的原生子窗口，没有浏览器 UI，实测：
//
//   * `chrome.action.openPopup()` → Promise 成功，但只多出一个**空白**的
//     `Chrome_WidgetWin`，内容不渲染；
//   * `chrome.sidePanel.open()`   → Promise 成功，什么都不建。
//
// 所以外壳自己开第二个 CEF 浏览器，指向 `chrome-extension://<id>/popup.html`，
// 挂在本控件的原生子窗口上。位置、大小、开关全由外壳控制——这才是「整合在
// 主窗口里」而不是「又弹一个 Chrome 窗口」。
//
// ===========================================================================
// 两种用途
// ===========================================================================
//
//   * **kPopup**：贴扩展图标旁，使用内核按 HTML/CSS 内容计算的尺寸，
//     内容范围 25×25 至 800×600，并限制在宿主可用区域。
//   * **kSidePanel**：主窗体内最右侧的共用面板，单窗口和双窗口使用同一布局。
//
// Popup 是无标题栏的独立气泡，加载完成后显示，DWM 提供圆角与阴影；
// side panel 保留标题栏与切换 tab。两者都使用原生 CEF 内容窗口。

#ifndef GRANCYPHER_HOST_EXTENSION_VIEW_H_
#define GRANCYPHER_HOST_EXTENSION_VIEW_H_

#include <functional>
#include <memory>
#include <set>
#include <string>

#include <QtCore/QList>
#include <QtCore/QPointer>
#include <QtWidgets/QWidget>

#include "grancypher/host/cef_host.h"

class QLabel;
class QHBoxLayout;
class ElaIconButton;

namespace grancypher {

class ExtensionView : public QWidget {
 public:
  enum class Kind {
    kPopup,      // 贴图标下方的小面板
    kSidePanel,  // 贴右缘的整高侧栏
  };

  explicit ExtensionView(QWidget* parent, Kind kind);
  ~ExtensionView() override;

  // 打开一个扩展页面。已经开着就只换地址（复用同一个 browser 不划算，
  // 直接关掉重建：扩展 popup 页面很轻）。
  bool Open(const QString& url, const QString& title,
            const std::string& style_script = {});
  void CloseView();
  void SetHeaderVisible(bool visible);
  bool is_open() const { return browser_ != 0; }
  bool has_pending_close() const { return !closing_generations_.empty(); }
  // 当前页面的标题，用来更新标题栏。
  QString title() const;
  QString url() const { return url_; }

  // ---- 多扩展侧栏的 tab ----
  //
  // 侧栏一次只能显示一个扩展的页面，但用户可能装了多个带侧栏的扩展。
  // 标题栏左侧放一排 24px 的 tab（扩展图标），点哪个换哪个——和 Chrome
  // 侧栏顶部的扩展选择器同一个意思，只是这里用图标省宽度。
  struct TabItem {
    QString url;
    QString title;
    QString icon_path;  // 绝对路径，空则用首字
  };
  // |active_url| 对应的 tab 显示按下态。少于 2 个时整排隐藏。
  void SetTabs(const QList<TabItem>& tabs, const QString& active_url);
  // 用户点了某个 tab。宿主负责 Open(url) 并再调一次 SetTabs 更新按下态。
  void SetTabActivatedHandler(std::function<void(const QString& url)> handler);

  // 用户点了关闭按钮 / 浏览器自己关了。
  void SetClosedHandler(std::function<void()> handler);
  void SetBeforeRevealHandler(std::function<void()> handler) {
    before_reveal_ = std::move(handler);
  }

  // 按当前控件几何把物理像素矩形同步给内核。父窗口移动、缩放后要调。
  void SyncBounds();
  void SetPopupAnchor(const QPoint& global_anchor);

 protected:
  void resizeEvent(QResizeEvent* event) override;
  void showEvent(QShowEvent* event) override;
  void paintEvent(QPaintEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void BuildUi();
  // 标题栏高度（逻辑像素）。
  static constexpr int kTitleHeight = 32;
  static constexpr int kTitleIcon = 12;
  static constexpr int kTitleButton = 24;

  Kind kind_ = Kind::kPopup;
  QWidget* content_ = nullptr;  // WA_NativeWindow：CEF 挂它下面
  QWidget* tabs_host_ = nullptr;
  QHBoxLayout* tabs_row_ = nullptr;
  QList<TabItem> tabs_;
  QString active_url_;
  QWidget* header_ = nullptr;
  QLabel* title_label_ = nullptr;
  ElaIconButton* close_ = nullptr;
  AuxBrowserId browser_ = 0;
  QString url_;
  QPoint popup_anchor_;
  QWidget* popup_owner_ = nullptr;
  bool popup_ready_ = false;
  void ApplyPopupFrame();
  // 「当前是第几次打开」。旧浏览器的销毁回调是异步的，可能在同一个视图
  // 已经开了新浏览器之后才到——回调里拿它和当前值比，旧的就什么也不做，
  // 否则会把新 popup 一起 hide 掉（切扩展图标 / 快速重开时）。
  int generation_ = 0;
  std::set<int> closing_generations_;
  // 控件析构后异步回调仍可能到达（browser 关闭是异步的），共享标志用来
  // 判断 this 是否还活着。
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
  std::function<void()> on_closed_;
  std::function<void()> before_reveal_;
  std::function<void(const QString&)> on_tab_activated_;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_EXTENSION_VIEW_H_
