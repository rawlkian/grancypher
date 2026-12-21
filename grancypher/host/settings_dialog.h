// Copyright 2026 Grancypher. All rights reserved.
//
// 设置界面。
//
// ===========================================================================
// 为什么用 ElaSkybound 控件自绘，而不是嵌一个 CEF 浏览器
// ===========================================================================
//
// 三种落法在 docs/10-rewrite-status.md 里权衡过：
//
//   1. CEF 子浏览器 + 本地 HTML —— 表单能力最强，但要多一个 renderer 进程
//      （空载约 80 MB），而且 Dawn/Dusk 主题得在 Web 侧再实现一遍。
//   2. Direct2D / 自绘 —— 91 个设置项，工作量大得离谱。
//   3. ElaSkybound 控件 —— 现在选的这条。
//
// 选 3 的理由：91 个设置项里 60 多个是「开关 / 下拉 / 数字 / 文本框」，
// Ela 都有现成控件（ElaToggleSwitch / ElaComboBox / ElaSpinBox / ElaSlider /
// ElaLineEdit），主题切换跟着外壳自动走，不需要两套配色。代价是加设置项要
// 改 C++ 重编，但设置项本身不常变。
//
// ===========================================================================
// 保存语义
// ===========================================================================
//
// 控件一改就写回 AppSettings（内存），并标记 changed_。底部三个按钮决定
// 什么时候真正落盘：
//
//   * 应用：调用 ApplyCallback 写 settings.json / bookmarks.json，刷新运行
//     时状态，但不关窗；成功后把当前值记为新的「取消」基线。
//   * 确定：先应用，再关闭窗口（exec() 返回 Accepted）。
//   * 取消 / Esc / 关闭按钮：把 AppSettings 与书签恢复到打开窗口或上次
//     「应用」时的快照，并撤销语言、主题、强调色、透明度、静音、日志这些
//     当场生效的外观/运行状态（exec() 返回 Rejected）。
//
// 代理 / UA / 图形后端 / 缓存优化 是内核命令行的一部分，改完必须重启进程
// 才生效（CEF 没有运行时改代理的公开接口，旧版也是重启生效）。
// restart_required() 返回「已经应用、但还需要重启」的累计状态，调用方据此
// 提示用户。配置增删、删除数据、安装扩展这类一次性操作无法回滚，执行即生效。

#ifndef GRANCYPHER_HOST_SETTINGS_DIALOG_H_
#define GRANCYPHER_HOST_SETTINGS_DIALOG_H_

#include <functional>
#include <string>
#include <vector>

#include <ElaDialog.h>

#include "grancypher/core/app_settings.h"
#include "grancypher/core/bookmark_store.h"
#include "grancypher/core/profile_manager.h"

class QLabel;
class QListWidget;
class QPaintEvent;
class QShowEvent;
class QStackedWidget;
class QVBoxLayout;
class ElaComboBox;
class ElaCheckBox;
class ElaPushButton;
class ElaText;
class ElaToggleSwitch;

namespace grancypher {

class SettingsDialog : public ElaDialog {
  Q_OBJECT

 public:
  // 落盘回调。|settings_changed| / |bookmarks_changed| 表示本次需要写哪些
  // 文件；失败时写 |error| 并返回 false，对话框保持打开。
  using ApplyCallback = std::function<bool(bool settings_changed,
                                           bool bookmarks_changed,
                                           std::string* error)>;

  // |settings| 与 |store| 都由调用方持有，对话框只改内容不负责生命周期。
  // |profiles| 与 |profile_name| 用于「配置」页（增删改名、切默认）。
  SettingsDialog(AppSettings* settings,
                 BookmarkStore* store,
                 ProfileManager* profiles,
                 std::string profile_name,
                 ApplyCallback apply_callback,
                 QWidget* parent = nullptr,
                 bool profiles_only = false);
  ~SettingsDialog() override;

  // 当前还有没有尚未「应用」的设置改动。
  bool changed() const { return changed_; }
  void SetWelcomeHandler(std::function<void()> handler) { welcome_handler_ = std::move(handler); }
  // 已经应用、但需要重启进程才生效的改动。
  bool restart_required() const { return applied_restart_required_; }
  // 当前还有没有尚未「应用」的书签改动。
  bool bookmarks_changed() const { return bookmarks_changed_; }

  // 供调用方在外部（例如菜单）直接跳到某一页。
  void ShowPage(const QString& title);
  void ShowProfileAction(const std::string& identity, const QString& action = QString());

  // 置顶是主窗口的属性。设置窗口没有自己的图钉按钮，标题栏上那个也去掉
  // 了，这里只跟随主窗口同步 z-order（对话框是非模态的，打开期间主窗口
  // 竖栏也能切置顶）。
  void SetAlwaysOnTop(bool enabled);

 protected:
  // 窗口底色是渐变，不是 ElaDialog 的纯色。见 ui_surface.h。
  void paintEvent(QPaintEvent* event) override;
  void showEvent(QShowEvent* event) override;
  // Esc / 标题栏关闭都走「取消」语义。
  void reject() override;

 private:
  bool profiles_only_ = false;
  void LaunchProfile(const std::string& identity);
  void ChooseProfileDirectory();
  void BuildFooter();
  // 应用当前改动。|close_after| 为 true 时成功后关闭窗口。
  bool CommitPending(bool close_after);
  // 回到打开窗口 / 上次「应用」时的快照，并撤销当场生效的状态。
  void RestoreOriginalState();

  // ---- 页面构建 ----
  // 普通设置页面对应导航列表十项；「配置」页仅用于用户配置管理。
  void BuildGeneralPage(QVBoxLayout* column);
  void BuildGamePage(QVBoxLayout* column);
  void BuildTarouPage(QVBoxLayout* column);
  void BuildAppearancePage(QVBoxLayout* column);
  void BuildNetworkPage(QVBoxLayout* column);
  void BuildPerformancePage(QVBoxLayout* column);
  void BuildShortcutPage(QVBoxLayout* column);
  void BuildProfilePage(QVBoxLayout* column);
  void BuildBookmarkPage(QVBoxLayout* column);
  void BuildDataPage(QVBoxLayout* column);
  void BuildDiagnosticsPage(QVBoxLayout* column);

  // 页面**按需**构建。构造时只搭空壳（导航项 + 空白滚动区），第一次切到
  // 那一页才真正塞控件。10 页一次性建完要几百毫秒，用户点齿轮之后会先
  // 等一段空白才见到窗口；按需建之后打开只花「一页」的时间。
  void EnsurePageBuilt(int index);
  // 按这一页内容的实际最小宽度抬窗口最小宽：QScrollArea 不把内容的
  // minimumSizeHint 报给外层布局，不抬的话行尾控件会被横向挤出可视区。
  void RaiseMinimumWidthForPage(int index, QWidget* page);
  // 各页的构建函数 / 列布局 / 是否已建，下标与导航项一一对应。
  std::vector<void (SettingsDialog::*)(QVBoxLayout*)> page_builders_;
  std::vector<QVBoxLayout*> page_columns_;
  std::vector<bool> page_built_;
  // 建过的页里最宽那一页要多宽才放得下；showEvent 重设最小宽时要拿它兜底，
  // 否则重新显示一次就把抬上去的最小宽抹平了。
  int content_min_width_ = 0;

  // ---- 通用小工具 ----  // 加一个分节标题（「网络」「缓存」这类）。标题下面会自动开一张卡片，
  // 后续 AddRow / AddSectionWidget 都落进这张卡片，行与行之间画一条发丝线。
  // |badge| 非空时作为标题右侧的紧凑标记（如「需重启」），不再单独占一行。
  void AddSection(QVBoxLayout* column, const QString& title,
                  const QString& badge = QString());
  // 往当前分节卡片里放一个自定义控件（列表、按钮行、状态文字）。
  // |top| / |bottom| 是卡片内边距，默认 10。
  void AddSectionWidget(QVBoxLayout* column, QWidget* widget, int top = 10,
                        int bottom = 10);
  // 加一行「标题 + 说明 + 控件」。
  void AddRow(QVBoxLayout* column, const QString& title, const QString& hint,
              QWidget* control);
  // 加一个开关行。|on_change| 在值变了之后调，用来做「这个开关还要顺带
  // 改别的字段」这种联动（侧栏分段顺序就是）。|inverted| = true 时开关
  // 勾选表示字段为 false（「禁用 X」这类反向文案）。
  ElaToggleSwitch* AddToggle(QVBoxLayout* column, const QString& title,
                             const QString& hint, bool* target,
                             bool restart = false,
                             std::function<void()> on_change = {},
                             bool inverted = false);
  // 加一个下拉行。|names| 与枚举顺序一一对应。返回值便于额外接线。
  ElaComboBox* AddCombo(QVBoxLayout* column, const QString& title,
                        const QString& hint, const QStringList& names,
                        int* target, bool restart = false);
  // 加一个整数行。
  void AddSpin(QVBoxLayout* column, const QString& title, const QString& hint,
               int minimum, int maximum, int step, int* target,
               bool restart = false);
  // 加一个 0~1 的百分比滑杆行。|minimum_percent| > 0 时滑杆下限抬高
  // （窗口不透明度用 35，和旧版夹取值一致）。返回整行控件，低占用模式要置灰。
  QWidget* AddPercent(QVBoxLayout* column, const QString& title,
                      const QString& hint, double* target,
                      std::function<void()> on_change = {},
                      int minimum_percent = 0);
  // 加一个「最小~最大」的浮点滑杆行。缩放倍数这类不是百分比的量用它。
  void AddRange(QVBoxLayout* column, const QString& title, const QString& hint,
                double minimum, double maximum, double step, double* target,
                std::function<void()> on_change = {});
  // 加一个文本行。
  void AddText(QVBoxLayout* column, const QString& title, const QString& hint,
               std::string* target, bool restart = false);

  // 刷新配置页的列表（新建/改名/删除后调用）。
  void ReloadProfileList();
  void UpdateProfileActions();
  // 按 settings_->shortcut_bindings 重建快捷键页的行（增删后调用）。
  void ReloadShortcutRows();
  // 强调色 / 明暗变化后重算列表的悬停与选中底色（QSS 是缓存值）。
  void ApplyListStyles();
  // 低占用模式接管的外观项（材质 / 材质强度 / 窗口不透明度）置灰。
  // 外观页和性能页都是按需构建的，任何一边建完、以及开关被点动之后，都要
  // 重新走一遍这里；它只读 settings_ 里的当前值，对空指针安全。
  void SyncLowUsageControls();
  // 当前分节的卡片。AddSection 创建，AddRow / AddSectionWidget 往里塞。
  void EnsureSectionCard(QVBoxLayout* column);

  AppSettings* settings_ = nullptr;
  BookmarkStore* store_ = nullptr;
  ProfileManager* profiles_ = nullptr;
  std::string profile_name_;

  QListWidget* nav_ = nullptr;
  QStackedWidget* pages_ = nullptr;

  // 配置页等列表要留引用，方便刷新。
  QListWidget* profile_list_ = nullptr;
  ElaText* profile_hint_ = nullptr;
  ElaCheckBox* profile_select_all_ = nullptr;
  ElaPushButton* profile_delete_button_ = nullptr;
  ElaPushButton* profile_launch_button_ = nullptr;
  ElaPushButton* profile_rename_button_ = nullptr;
  ElaPushButton* profile_default_button_ = nullptr;
  ElaPushButton* profile_move_up_button_ = nullptr;
  ElaPushButton* profile_move_down_button_ = nullptr;
  // 「数据」页备份/还原的即时结果。不用弹窗打断，留在页面上方便对照。
  ElaText* data_status_ = nullptr;
  // 「清除浏览器数据」的状态行（E8）。
  ElaText* clear_status_ = nullptr;
  // 缓存面板：统计结果与操作结果（P2 缓存面板）。
  ElaText* cache_stats_ = nullptr;
  ElaText* cache_status_ = nullptr;
  // 缓存位置（E5）。显示当前/待切换目录，改完重启生效。
  ElaText* cache_location_ = nullptr;
  // 托管资源缓存（I1-I8）的统计行，与内核 HTTP 缓存分开显示。
  ElaText* managed_cache_stats_ = nullptr;
  // 快捷键页的行容器。每行 = 手势捕获 + 动作下拉 + 书签下拉 + 删除。
  QWidget* shortcut_rows_ = nullptr;
  QVBoxLayout* shortcut_rows_layout_ = nullptr;
  // 当前分节卡片（AddSection 之后、下一节之前的所有行都放进它）。
  QWidget* section_card_ = nullptr;
  QVBoxLayout* section_layout_ = nullptr;

  // 低占用模式接管的三项外观控件（SyncLowUsageControls 用）。开关本身在性能页，
  // 被接管的值在外观页，两页谁先建都不确定，所以两边都留引用。
  ElaComboBox* surface_mode_combo_ = nullptr;
  QWidget* material_strength_row_ = nullptr;
  QWidget* window_opacity_row_ = nullptr;

  // 填列表时置 true，避免 setCheckState 触发 itemChanged 又写回一遍
  // （那会把「正在重建列表」误当成用户点了勾）。
  // 重建快捷键行时禁用联动回调，避免 setCurrentIndex 被当成用户改动作。
  bool loading_shortcut_rows_ = false;

  ApplyCallback apply_callback_;
  std::function<void()> welcome_handler_;
  QWidget* footer_ = nullptr;
  ElaText* footer_status_ = nullptr;

  // 取消基线：打开窗口时拍一份，每次「应用」成功后更新。
  AppSettings original_settings_;
  std::vector<Bookmark> original_bookmarks_;

  bool changed_ = false;
  bool restart_required_ = false;
  bool bookmarks_changed_ = false;
  // 已经落盘、等待重启的累计标记（取消未应用的改动不会清掉它）。
  bool applied_restart_required_ = false;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_SETTINGS_DIALOG_H_
