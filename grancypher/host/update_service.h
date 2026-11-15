// Copyright 2026 Grancypher. All rights reserved.
//
// K1：启动检查更新。只发一个 GET，解析交给 core/update_check。
// K2：下载 + SHA-256 校验 + 便携包解压 + 交给 PowerShell 脚本替换并重启。
//
// 旧版用 HttpClient 直连 GitHub API（30 秒超时）。这里用 QtNetwork，
// 理由和书签远程图标一样：外壳已经链了 Qt6Network，不必为一次 GET 引入
// 第二套 HTTP 栈。代理跟随系统设置。

#ifndef GRANCYPHER_HOST_UPDATE_SERVICE_H_
#define GRANCYPHER_HOST_UPDATE_SERVICE_H_

#include <QObject>
#include <QString>

#include <functional>
#include <string>

#include "grancypher/core/update_check.h"

class QFile;
class QCryptographicHash;
class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace grancypher {

struct UpdateCheckResult {
  enum class Status {
    kNoUpdate,
    kUpdate,
    kFailed,
  };
  Status status = Status::kFailed;
  AppRelease release;
  std::string error;
};

struct UpdateDownloadResult {
  enum class Status {
    kReady,
    kFailed,
  };
  Status status = Status::kFailed;
  QString package_path;  // 下载下来的 zip（便携包）或 Setup exe
  QString payload_root;  // 便携包解压后应作为安装根的目录；安装版为空
  bool installer = false;
  std::string error;
};

// 下载 / 校验阶段回调；|total| 是 Release 里声明的字节数。
using UpdateProgress = std::function<void(qint64 received, qint64 total)>;

struct UpdateApplyResult {
  bool started = false;
  std::string error;
};

class UpdateService : public QObject {
 public:
  explicit UpdateService(QObject* parent = nullptr);
  ~UpdateService() override;

  // 已有请求在跑时忽略本次调用（启动只查一次，不需要排队）。
  void CheckAsync(std::function<void(UpdateCheckResult)> callback);
  void Cancel();
  bool busy() const { return reply_ != nullptr || download_reply_ != nullptr; }

  // K2：下载资产到临时目录，边下边算 SHA-256，长度 / 摘要不符即失败；
  // 便携包随后解压到 `<临时目录>/payload` 并按 core 规则校验条目。
  // 失败时会清掉整个临时目录，成功时保留（更新脚本和备份都在里面）。
  void DownloadAsync(const AppRelease& release,
                     bool accelerate,
                     UpdateProgress progress,
                     std::function<void(UpdateDownloadResult)> callback);
  bool downloading() const { return download_reply_ != nullptr; }
  void CancelDownload();

  // 写 plan.json / ApplyUpdate.ps1，用 Windows PowerShell 拉起更新脚本。
  // 脚本会先等本进程退出，再替换文件并带 --profile 重启。
  // ready.flag 在事件循环里等（最多 10 秒），回调只触发一次；started 为
  // true 时调用方应立即退出。
  void StartApply(const QString& package_path,
                  const QString& payload_root,
                  bool installer,
                  const QString& profile,
                  std::function<void(UpdateApplyResult)> callback);

 private:
  void Finish(UpdateCheckResult result);
  void Fail(const std::string& message);

  void StartDownloadAttempt(const QString& url);
  void StopDownloadAttempt();
  void WriteDownloadedData();
  void FinishDownload(UpdateDownloadResult result, bool cleanup);
  void FailDownload(const std::string& message, bool retry_direct = false);
  void CleanupDownloadFiles();

  void PollApplyReady();
  void FinishApply(UpdateApplyResult result);

  QNetworkAccessManager* network_ = nullptr;
  QNetworkReply* reply_ = nullptr;
  QTimer* timeout_ = nullptr;
  std::function<void(UpdateCheckResult)> callback_;

  QNetworkReply* download_reply_ = nullptr;
  QTimer* download_timeout_ = nullptr;
  QFile* download_file_ = nullptr;
  QCryptographicHash* download_hash_ = nullptr;
  qint64 download_received_ = 0;
  AppRelease download_release_;
  QString download_dir_;
  QString download_path_;
  QString download_direct_fallback_;
  UpdateProgress download_progress_;
  std::function<void(UpdateDownloadResult)> download_callback_;

  QTimer* apply_timer_ = nullptr;
  QString apply_ready_path_;
  QString apply_directory_;
  int apply_ticks_ = 0;
  std::function<void(UpdateApplyResult)> apply_callback_;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_UPDATE_SERVICE_H_
