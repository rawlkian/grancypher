// Copyright 2026 Grancypher. All rights reserved.
// chrome://extensions WebUI 只作为 developerPrivate 接口宿主，界面由注入的
// Grancypher 风格管理页接管，嵌在共享外壳窗框里。

#ifndef GRANCYPHER_HOST_EXTENSION_MANAGER_H_
#define GRANCYPHER_HOST_EXTENSION_MANAGER_H_

#include <functional>
#include <string>
#include <vector>

#include <ElaDialog.h>
#include <QString>
#include <QStringList>

class QCloseEvent;
class QGridLayout;
class QLabel;
class QMoveEvent;
class QPaintEvent;
class QPoint;
class QResizeEvent;
class QStackedWidget;
class QWidget;
class ElaLineEdit;
class ElaToggleSwitch;

namespace grancypher {

struct AppSettings;

// 一条扩展的展示数据。由 manifest.json + 内核装载结果拼出来。
struct ExtensionManagerEntry {
  QString folder;
  QString name;
  QString version;
  QString description;
  QString icon_path;
  QString extension_id;
  QStringList permissions;
  QStringList host_permissions;
  bool enabled = true;
  bool manifest_ok = false;
  QString manifest_error;
};

struct ExtensionManagerCallbacks {
  // 内核分配给这个目录的扩展 id；没装载时返回空串。
  std::function<QString(const QString& folder)> extension_id;
  std::function<void(const QString& id, bool pinned)> pin_changed;
  std::function<void(const QString& id)> reload_unpacked;
  // 写 settings.json。失败时把原因写进 |error|。
  std::function<bool(QString* error)> save_settings;
  // 扩展目录已经写进 settings，立刻装进内核。失败时把原因写进 |error|。
  std::function<bool(const QString& folder, QString* error)> install;
  // 移除扩展：内核卸载 + 摘掉竖栏按钮。settings 由本窗口负责改。
  std::function<void(const QString& folder)> remove;
};

class ExtensionManagerWindow : public ElaDialog {
 public:
  ExtensionManagerWindow(AppSettings* settings,
                         ExtensionManagerCallbacks callbacks,
                         QWidget* parent = nullptr);
  ~ExtensionManagerWindow() override;

  // 重新读扩展状态并刷新页面（页面自带轮询，这里用于外部状态变化时立即推送）。
  void Reload();

  // 打开某个扩展的详情；|folder| 为空时回到列表默认选中项。
  void ShowExtension(const QString& folder);

  // 等注入的管理页完成首帧渲染后再显示窗口，避免先闪出原生 chrome://extensions。
  void ShowWhenReady();

 protected:
  void paintEvent(QPaintEvent* event) override;
  void showEvent(QShowEvent* event) override;
  void closeEvent(QCloseEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void moveEvent(QMoveEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void EnsureBrowser();
  void Reveal();
  void ShowLoadError();
  void CloseBrowser();
  void SyncBrowserBounds();
  // CEF 的页面子窗口铺满内容区，把边框的命中测试吃掉了；给内容区和它下面的
  // 子窗口装一条「边缘让路」的子类化，边框才拖得动。
  void InstallEdgeHitTest();
  void RestoreGeometry();
  void SaveGeometry();
  void ApplyTheme();
  QByteArray PinnedState() const;
  AppSettings* settings_ = nullptr;
  std::function<QString(const QString&)> resolver_;
  std::function<void(const QString&, bool)> pin_changed_;
  std::function<void(const QString&)> reload_unpacked_;
  std::function<bool(QString*)> save_settings_;
  QByteArray pinned_state_;
  QWidget* viewport_ = nullptr;
  QLabel* load_error_ = nullptr;
  int browser_ = 0;
  int browser_generation_ = 0;
  QString detail_folder_;
  int focus_seq_ = 0;
  QString target_url_ = QStringLiteral("chrome://extensions/");
  // 几何记忆：构造时的 restore 不算用户操作，之后的 resize/move 才算。
  bool geometry_ready_ = false;
  bool geometry_dirty_ = false;
  bool page_ready_ = false;
  bool pending_show_ = false;
  int show_generation_ = 0;
};

}  // namespace grancypher
#endif  // GRANCYPHER_HOST_EXTENSION_MANAGER_H_
