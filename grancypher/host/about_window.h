// Copyright 2026 Grancypher. All rights reserved.
//
// K4：「关于 Grancypher」窗口。
//
// 版式与设置页共用同一套：应用图标 + 品牌名头部、分节标记 + 卡片、
// 卡片内发丝线、右侧控件。窗口固定 480×500，标题栏 30px。
//
// 更新逻辑直接复用 `UpdateService`（K1/K2），但进度和状态画在窗口里，
// 不再另开下载对话框——和旧版一致。
//
// 窗口是普通 Qt 顶层窗口，不是 ElaDialog：固定尺寸，标题栏用 ElaAppBar
// 只为拿到和其他外壳窗口一致的拖拽 / 关闭按钮，不引入对话框的按钮组。
// 和其它窗口一样参与统一表面模型（原生材质 + 同一块 WindowBase 表面）。

#ifndef GRANCYPHER_HOST_ABOUT_WINDOW_H_
#define GRANCYPHER_HOST_ABOUT_WINDOW_H_

#include <functional>
#include <memory>
#include <string>

#include <QtCore/QByteArray>
#include <QtCore/QPointer>
#include <QtWidgets/QWidget>

#include "grancypher/core/update_check.h"

class QLabel;
class ElaAppBar;
class ElaProgressBar;
class ElaPushButton;
class ElaText;
class ElaToggleSwitch;

namespace grancypher {

class AppSettings;
class UpdateService;
struct UpdateCheckResult;
struct UpdateDownloadResult;

class AboutWindow : public QWidget {
 public:
  // 宿主提供的小钩子：保存设置、关主窗口、当前配置名。
  //
  // 不直接持有 settings 的落盘逻辑：SaveSettings 需要配置路径，而路径
  // 属于 qt_main 的作用域。钩子让这个类只关心界面与更新流程。
  struct Hooks {
    // 勾选「启动时检查更新」。返回空串表示保存成功，否则是错误文案。
    std::function<std::string(bool)> set_check_for_updates;
    // 安装前保存全部设置；返回 false 时仍然继续更新（旧版也只记日志）。
    std::function<bool()> save_settings;
    // 更新脚本已就绪，关闭主窗口（qt_main 负责保存与退出）。
    std::function<void()> close_for_update;
    // 当前配置名，传给 ApplyUpdate.ps1 用于重启。
    std::function<QString()> profile_name;
  };

  AboutWindow(QWidget* parent,
              AppSettings* settings,
              UpdateService* updates,
              Hooks hooks);
  ~AboutWindow() override;

  // 启动检查已经发现新版本时，打开窗口直接展示它。
  void ShowRelease(const AppRelease& release);

  void SetAlwaysOnTop(bool enabled);

 protected:
  void paintEvent(QPaintEvent* event) override;
  void closeEvent(QCloseEvent* event) override;
  // 把 WM_NCCALCSIZE / 命中测试交给 ElaAppBar，客户区铺满整个 HWND，
  // 和 ElaWindow 一样不再留系统非客户区的灰环。
  bool nativeEvent(const QByteArray& eventType,
                   void* message,
                   qintptr* result) override;

 private:
  void BuildUi();
  void CheckForUpdates();
  void HandleCheckResult(const UpdateCheckResult& result);
  void BeginDownload();
  void HandleDownloadResult(const UpdateDownloadResult& result);
  void CancelDownload();

  ElaAppBar* app_bar_ = nullptr;
  ElaToggleSwitch* startup_check_ = nullptr;
  ElaPushButton* check_button_ = nullptr;
  ElaPushButton* install_button_ = nullptr;
  ElaPushButton* cancel_button_ = nullptr;
  ElaPushButton* changelog_button_ = nullptr;
  ElaProgressBar* progress_ = nullptr;
  ElaText* status_ = nullptr;
  QLabel* release_link_ = nullptr;

  AppSettings* settings_ = nullptr;
  UpdateService* updates_ = nullptr;
  Hooks hooks_;
  AppRelease release_;
  bool has_release_ = false;
  // 下载/检查是否由本窗口发起；窗口关掉时据此取消，不误伤菜单发起的任务。
  std::shared_ptr<bool> download_active_;
  std::shared_ptr<bool> check_active_;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_ABOUT_WINDOW_H_
