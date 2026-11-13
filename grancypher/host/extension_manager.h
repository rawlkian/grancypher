// Copyright 2026 Grancypher. All rights reserved.
// Native Chrome extensions WebUI hosted inside the shared shell frame.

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

  // 重新读 manifest / 内核状态并重建卡片。窗口每次打开都会调一次。
  void Reload();

  // 直接打开某个扩展的详情页；|folder| 为空时回到卡片网格。
  void ShowExtension(const QString& folder);

 protected:
  void paintEvent(QPaintEvent* event) override;
  void showEvent(QShowEvent* event) override;
  void closeEvent(QCloseEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void moveEvent(QMoveEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void EnsureBrowser();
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
  int browser_ = 0;
  QString detail_folder_;
  QString target_url_ = QStringLiteral("chrome://extensions/");
  // 几何记忆：构造时的 restore 不算用户操作，之后的 resize/move 才算。
  bool geometry_ready_ = false;
  bool geometry_dirty_ = false;
};

}  // namespace grancypher
#endif  // GRANCYPHER_HOST_EXTENSION_MANAGER_H_
