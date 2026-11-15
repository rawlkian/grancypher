// Copyright 2026 Grancypher. All rights reserved.

#include "update_service.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QTimer>
#include <QUrl>
#include <QUuid>

#include <QtCore/private/qzipreader_p.h>

#include <memory>
#include <utility>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winver.h>

#include "grancypher/core/update_package.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/process_disguise.h"
#include "grancypher/host/update_apply_script.h"

namespace grancypher {
namespace {

constexpr int kTimeoutMs = 30 * 1000;

QString ApiEndpoint() {
  // 测试钩子：本机没有外网，用本地 HTTP 服务喂一份 Release JSON。
  const QString override_url = qEnvironmentVariable("GRANCYPHER_UPDATE_API");
  if (!override_url.isEmpty()) {
    return override_url;
  }
  return QStringLiteral("https://api.github.com/repos/") +
         QString::fromUtf8(kReleaseRepository) + QStringLiteral("/releases/latest");
}

// 旧版用 RuntimeInformation.ProcessArchitecture 拼资产名。这里按编译目标判断。
const char* ArchitectureName() {
#if defined(_M_ARM64) || defined(__aarch64__)
  return "arm64";
#else
  return "x64";
#endif
}

// 旧版用程序目录里有没有 unins000.exe 判断「安装版」（找 Setup.exe）
// 还是「便携版」（找 Portable.zip）。
bool InstalledFromSetup() {
  return QFileInfo::exists(QCoreApplication::applicationDirPath() +
                           QStringLiteral("/unins000.exe"));
}

AppVersion CurrentVersion() {
  AppVersion version;
  ParseAppVersion(kAppVersion, &version);
  return version;
}

// 测试钩子：本机可以把资产 URL 指到本地 HTTP 服务，用自己打的 zip 验证
// 下载 / 摘要 / 解压。Release 里的长度与 SHA-256 仍按真实规则校验。
QString DownloadUrlFor(const UpdateAsset& asset) {
  const QString override_url = qEnvironmentVariable("GRANCYPHER_UPDATE_ASSET_URL");
  return override_url.isEmpty() ? QString::fromStdString(asset.url) : override_url;
}

QString AcceleratedDownloadUrl(const QString& direct_url) {
  if (qEnvironmentVariableIsSet("GRANCYPHER_UPDATE_ASSET_URL")) {
    return qEnvironmentVariable("GRANCYPHER_UPDATE_TEST_MIRROR_URL");
  }
  const QString official_prefix = QStringLiteral("https://github.com/") +
      QString::fromUtf8(kReleaseRepository) + QStringLiteral("/releases/download/");
  const QUrl parsed(direct_url);
  if (!parsed.isValid() || !direct_url.startsWith(official_prefix) ||
      parsed.hasQuery() || parsed.hasFragment()) {
    return {};
  }
  return QStringLiteral("https://gh-proxy.org/") + direct_url;
}

constexpr char kReleaseExecutable[] = "Grancypher.exe";

// 本机 libcef.dll 的运行时 key（ProductVersion 里的 chromium 版本）。
// 读不到就是空串，更新检查随后只找全量包。
std::string LocalCefRuntimeKey() {
  const QString path = QCoreApplication::applicationDirPath() +
                       QStringLiteral("/libcef.dll");
  const std::wstring native = QDir::toNativeSeparators(path).toStdWString();
  DWORD ignored = 0;
  const DWORD size = GetFileVersionInfoSizeW(native.c_str(), &ignored);
  if (size == 0) {
    return {};
  }
  std::vector<BYTE> buffer(size);
  if (!GetFileVersionInfoW(native.c_str(), 0, size, buffer.data())) {
    return {};
  }
  struct Translation {
    WORD language;
    WORD codepage;
  };
  Translation* translations = nullptr;
  UINT translation_bytes = 0;
  if (!VerQueryValueW(buffer.data(), L"\\VarFileInfo\\Translation",
                      reinterpret_cast<LPVOID*>(&translations),
                      &translation_bytes) ||
      translation_bytes < sizeof(Translation)) {
    return {};
  }
  const UINT count = translation_bytes / sizeof(Translation);
  for (UINT i = 0; i < count; ++i) {
    const QString sub_block = QString::asprintf(
        "\\StringFileInfo\\%04x%04x\\ProductVersion",
        translations[i].language, translations[i].codepage);
    const std::wstring sub_block_wide = sub_block.toStdWString();
    wchar_t* value = nullptr;
    UINT value_bytes = 0;
    if (!VerQueryValueW(buffer.data(), sub_block_wide.c_str(),
                        reinterpret_cast<LPVOID*>(&value), &value_bytes) ||
        value == nullptr || value_bytes <= sizeof(wchar_t)) {
      continue;
    }
    const std::string key =
        CefRuntimeKeyFromVersion(QString::fromWCharArray(value).toStdString());
    if (!key.empty()) {
      return key;
    }
  }
  return {};
}

QString OriginalExecutableName() {
  const std::wstring original = grancypher::OriginalExecutableFileName();
  if (!original.empty()) {
    return QString::fromStdWString(original);
  }
  return QFileInfo(QCoreApplication::applicationFilePath()).fileName();
}

// 便携包解压到 <临时目录>/payload，目录结构保留 zip 里的相对路径；
// 返回的根目录已经剥掉「主程序所在那一层」（旧版同样把 payload 当安装根）。
bool ExtractPortablePayload(const QString& archive,
                            const QString& staging,
                            const QString& executable_name,
                            QString* payload_root,
                            std::string* error) {
  QZipReader reader(archive);
  if (!reader.isReadable()) {
    *error = "无法读取更新包（zip 无效或已损坏）。";
    return false;
  }
  const QList<QZipReader::FileInfo> infos = reader.fileInfoList();
  std::vector<PayloadEntry> entries;
  entries.reserve(static_cast<size_t>(infos.size()));
  for (const QZipReader::FileInfo& info : infos) {
    PayloadEntry entry;
    entry.name = info.filePath.toStdString();
    entry.size = static_cast<long long>(info.size);
    entry.is_dir = info.isDir;
    entry.is_symlink = info.isSymLink;
    entries.push_back(std::move(entry));
  }
  std::string prefix;
  if (!ValidateUpdatePayload(entries, executable_name.toStdString(), &prefix,
                             error)) {
    return false;
  }

  QDir staging_dir(staging);
  if (!QDir().mkpath(staging_dir.absolutePath())) {
    *error = "无法创建更新包解压目录。";
    return false;
  }
  // 不用 QZipReader::extractAll：它把 fileData() 的结果直接写盘，不检查
  // 是否取到数据，取不到时留下一堆 0 字节文件还返回 true。fileData() 又按
  // 条目的**原始**名字匹配，而 fileInfoList() 报的是转换过分隔符的路径：
  // PowerShell 的 Compress-Archive 在条目名里写 `\`，于是每次查找都落空。
  // 逐条解压，反斜杠名字再按原生分隔符重试，并逐个核对大小。
  for (const QZipReader::FileInfo& info : infos) {
    const QString target = staging_dir.filePath(info.filePath);
    if (info.isDir) {
      if (!QDir().mkpath(target)) {
        *error = "无法创建更新包解压目录。";
        return false;
      }
      continue;
    }
    QByteArray data = reader.fileData(info.filePath);
    if (static_cast<qint64>(data.size()) != info.size) {
      QByteArray native_data =
          reader.fileData(QDir::toNativeSeparators(info.filePath));
      if (static_cast<qint64>(native_data.size()) == info.size) {
        data = std::move(native_data);
      }
    }
    if (static_cast<qint64>(data.size()) != info.size) {
      *error = "解压更新包失败（" + info.filePath.toStdString() +
               " 大小不符，包已损坏）。";
      return false;
    }
    if (!QDir().mkpath(QFileInfo(target).absolutePath())) {
      *error = "无法创建更新包解压目录。";
      return false;
    }
    QFile file(target);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()) {
      *error = "写入更新包文件失败（磁盘空间不足或无权限）。";
      return false;
    }
  }
  QDir root_dir(staging_dir);
  if (!prefix.empty()) {
    root_dir.setPath(staging_dir.filePath(QString::fromStdString(prefix)));
  }
  const QString exe_path = root_dir.filePath(executable_name);
  QFile exe_file(exe_path);
  if (!exe_file.open(QIODevice::ReadOnly) || exe_file.size() <= 0) {
    *error = "解压后的更新包缺少 " + executable_name.toStdString() + "。";
    return false;
  }
  if (exe_file.read(2) != "MZ") {
    *error = "更新包中的 " + executable_name.toStdString() +
             " 不是有效的可执行文件。";
    return false;
  }
  *payload_root = QDir::toNativeSeparators(root_dir.absolutePath());
  return true;
}

}  // namespace

UpdateService::UpdateService(QObject* parent)
    : QObject(parent), network_(new QNetworkAccessManager(this)) {}

UpdateService::~UpdateService() {
  Cancel();
  CancelDownload();
}

void UpdateService::Cancel() {
  if (reply_ != nullptr) {
    reply_->disconnect(this);
    reply_->abort();
    reply_->deleteLater();
    reply_ = nullptr;
  }
  if (timeout_ != nullptr) {
    timeout_->stop();
    timeout_->deleteLater();
    timeout_ = nullptr;
  }
  callback_ = nullptr;
}

void UpdateService::CheckAsync(std::function<void(UpdateCheckResult)> callback) {
  if (callback == nullptr || reply_ != nullptr) {
    return;
  }
  callback_ = std::move(callback);

  const QString endpoint = ApiEndpoint();
  QNetworkRequest request{QUrl(endpoint)};
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::NoLessSafeRedirectPolicy);
  request.setRawHeader("User-Agent", "Grancypher-Updater/1.0");
  request.setRawHeader("Accept", "application/vnd.github+json");
  request.setRawHeader("X-GitHub-Api-Version", "2022-11-28");

  reply_ = network_->get(request);
  timeout_ = new QTimer(this);
  timeout_->setSingleShot(true);
  QObject::connect(timeout_, &QTimer::timeout, this, [this] {
    if (reply_ == nullptr) {
      return;
    }
    QNetworkReply* reply = reply_;
    reply_ = nullptr;
    reply->disconnect(this);
    reply->abort();
    reply->deleteLater();
    Fail("检查更新超时（30 秒）");
  });
  QObject::connect(reply_, &QNetworkReply::finished, this, [this] {
    QNetworkReply* reply = reply_;
    if (reply == nullptr) {
      return;
    }
    reply_ = nullptr;
    if (timeout_ != nullptr) {
      timeout_->stop();
      timeout_->deleteLater();
      timeout_ = nullptr;
    }

    const int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError) {
      std::string message;
      if (status == 404) {
        message = "未找到公开正式版 Release，请检查更新仓库。";
      } else if (status == 403 || status == 429) {
        message = "GitHub 请求受限，请稍后重试。";
      } else {
        message = reply->errorString().toStdString();
        if (status > 0) {
          message += "（HTTP " + std::to_string(status) + "）";
        }
      }
      reply->deleteLater();
      Fail(message);
      return;
    }

    const std::string body = reply->readAll().toStdString();
    reply->deleteLater();

    UpdateCheckResult result;
    std::string parse_error;
    const std::string cef_key = LocalCefRuntimeKey();
    const UpdateParseOutcome outcome = ParseLatestRelease(
        body, CurrentVersion(), ArchitectureName(), InstalledFromSetup(),
        cef_key, &result.release, &parse_error);
    switch (outcome) {
      case UpdateParseOutcome::kNoUpdate:
        result.status = UpdateCheckResult::Status::kNoUpdate;
        LogApp(std::string("检查更新：已是最新（当前 ") + kAppVersion + "）");
        break;
      case UpdateParseOutcome::kUpdate: {
        result.status = UpdateCheckResult::Status::kUpdate;
        std::string detail = "，无匹配资产";
        if (result.release.has_asset) {
          detail = result.release.asset.app_only ? "，使用程序包"
                                                 : "，使用全量包";
        }
        LogApp(std::string("检查更新：发现新版本 ") +
               FormatAppVersion(result.release.version) + "（tag " +
               result.release.tag + detail + "）；本地 CEF " +
               (cef_key.empty() ? std::string("未知") : cef_key));
        break;
      }
      case UpdateParseOutcome::kInvalid:
        result.status = UpdateCheckResult::Status::kFailed;
        result.error = parse_error;
        LogApp("检查更新失败：" + parse_error);
        break;
    }
    Finish(std::move(result));
  });

  LogApp("开始检查更新: " + endpoint.toStdString());
}

void UpdateService::Finish(UpdateCheckResult result) {
  const std::function<void(UpdateCheckResult)> callback = callback_;
  if (timeout_ != nullptr) {
    timeout_->stop();
    timeout_->deleteLater();
    timeout_ = nullptr;
  }
  callback_ = nullptr;
  if (callback != nullptr) {
    callback(std::move(result));
  }
}

void UpdateService::Fail(const std::string& message) {
  UpdateCheckResult result;
  result.status = UpdateCheckResult::Status::kFailed;
  result.error = message;
  LogApp("检查更新失败：" + message);
  Finish(std::move(result));
}

// ---------------------------------------------------------------------------
// K2：下载 + 校验 + 解压
// ---------------------------------------------------------------------------

void UpdateService::DownloadAsync(
    const AppRelease& release,
    bool accelerate,
    UpdateProgress progress,
    std::function<void(UpdateDownloadResult)> callback) {
  if (callback == nullptr || download_reply_ != nullptr) {
    return;
  }
  const auto fail_now = [&callback](const std::string& message) {
    UpdateDownloadResult result;
    result.status = UpdateDownloadResult::Status::kFailed;
    result.error = message;
    LogApp("更新下载失败：" + message);
    callback(std::move(result));
  };
  if (!release.has_asset || release.asset.size <= 0 ||
      release.asset.sha256.size() != 64) {
    fail_now("该 Release 没有可用的更新包。");
    return;
  }
  // 资产名来自 Release，取 basename 防止带上目录部分。
  const QString file_name =
      QFileInfo(QString::fromStdString(release.asset.name)).fileName();
  if (file_name.isEmpty()) {
    fail_now("更新包文件名为空。");
    return;
  }

  download_release_ = release;
  download_progress_ = std::move(progress);
  download_callback_ = std::move(callback);
  download_received_ = 0;
  download_dir_ =
      QDir::tempPath() + QStringLiteral("/Grancypher-Updates/") +
      QUuid::createUuid().toString(QUuid::WithoutBraces);
  if (!QDir().mkpath(download_dir_)) {
    FailDownload("无法创建更新临时目录。");
    return;
  }
  download_path_ = QDir(download_dir_).filePath(file_name);
  download_file_ = new QFile(download_path_);
  if (!download_file_->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    FailDownload("无法写入更新包：" + download_file_->errorString().toStdString());
    return;
  }
  download_hash_ = new QCryptographicHash(QCryptographicHash::Sha256);

  const QString direct_url = DownloadUrlFor(release.asset);
  const QString mirror_url = accelerate ? AcceleratedDownloadUrl(direct_url) : QString();
  download_direct_fallback_ = mirror_url.isEmpty() ? QString() : direct_url;
  StartDownloadAttempt(mirror_url.isEmpty() ? direct_url : mirror_url);
}

void UpdateService::StartDownloadAttempt(const QString& url) {
  QNetworkRequest request{QUrl(url)};
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::NoLessSafeRedirectPolicy);
  request.setRawHeader("User-Agent", "Grancypher-Updater/1.0");
  request.setRawHeader("Accept", "application/vnd.github+json");
  request.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
  if (!download_direct_fallback_.isEmpty()) {
    request.setTransferTimeout(12 * 1000);
  }

  download_reply_ = network_->get(request);
  QNetworkReply* reply = download_reply_;
  download_timeout_ = new QTimer(this);
  download_timeout_->setSingleShot(true);
  QObject::connect(download_timeout_, &QTimer::timeout, this, [this] {
    FailDownload("下载更新超时（15 分钟）", /*retry_direct=*/true);
  });
  download_timeout_->start(15 * 60 * 1000);
  QObject::connect(download_reply_, &QNetworkReply::readyRead, this,
                   [this] { WriteDownloadedData(); });
  QObject::connect(reply, &QNetworkReply::finished, this, [this, reply] {
    if (download_reply_ != reply) return;
    WriteDownloadedData();
    if (download_reply_ != reply) {
      return;  // readyRead 阶段已经判定失败。
    }
    const int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError) {
      std::string message;
      if (status == 404) {
        message = "更新包下载地址不存在（HTTP 404）。";
      } else if (status == 403 || status == 429) {
        message = "GitHub 下载受限，请稍后重试。";
      } else {
        message = reply->errorString().toStdString();
        if (status > 0) {
          message += "（HTTP " + std::to_string(status) + "）";
        }
      }
      FailDownload(message, /*retry_direct=*/true);
      return;
    }
    if (download_received_ != download_release_.asset.size) {
      FailDownload("更新包长度校验失败（收到 " +
                   std::to_string(download_received_) + " / " +
                   std::to_string(download_release_.asset.size) + " 字节）。",
                   /*retry_direct=*/true);
      return;
    }
    const QString digest =
        QString::fromLatin1(download_hash_->result().toHex());
    const QString expected =
        QString::fromStdString(download_release_.asset.sha256).toLower();
    if (digest != expected) {
      FailDownload("更新包 SHA-256 校验失败，请重新下载。", /*retry_direct=*/true);
      return;
    }

    // 解压前关掉写句柄：Windows 上同一文件同时读写虽然可行，但没必要冒险。
    if (download_file_ != nullptr) {
      download_file_->close();
      delete download_file_;
      download_file_ = nullptr;
    }
    delete download_hash_;
    download_hash_ = nullptr;

    UpdateDownloadResult result;
    result.status = UpdateDownloadResult::Status::kReady;
    result.package_path = download_path_;
    result.installer = download_release_.asset.installer;
    if (!result.installer) {
      std::string error;
      QString root;
      if (!ExtractPortablePayload(download_path_, QDir(download_dir_).filePath(
                                                    QStringLiteral("payload")),
                                  QString::fromLatin1(kReleaseExecutable), &root, &error)) {
        FailDownload(error);
        return;
      }
      result.payload_root = root;
    }
    LogApp(std::string("更新包已下载并校验：") +
           download_path_.toStdString() +
           (result.installer
                ? "（安装版）"
                : download_release_.asset.app_only ? "（程序包，已解压）"
                                                   : "（便携版，已解压）"));
    FinishDownload(std::move(result), false);
  });

  LogApp("开始下载更新：" + url.toStdString() + "（" +
         std::to_string(download_release_.asset.size) + " 字节）");
}

void UpdateService::WriteDownloadedData() {
  if (download_reply_ == nullptr || download_file_ == nullptr ||
      download_hash_ == nullptr) {
    return;
  }
  const QByteArray chunk = download_reply_->readAll();
  if (chunk.isEmpty()) {
    return;
  }
  download_received_ += chunk.size();
  if (download_received_ > download_release_.asset.size) {
    FailDownload("更新包长度校验失败（超过 Release 声明的大小）。",
                 /*retry_direct=*/true);
    return;
  }
  download_hash_->addData(chunk);
  if (download_file_->write(chunk) != chunk.size()) {
    FailDownload("写入更新包失败：" +
                 download_file_->errorString().toStdString());
    return;
  }
  if (download_progress_ != nullptr) {
    download_progress_(download_received_, download_release_.asset.size);
  }
}

void UpdateService::StopDownloadAttempt() {
  if (download_reply_ != nullptr) {
    download_reply_->disconnect(this);
    if (download_reply_->isRunning()) {
      download_reply_->abort();
    }
    download_reply_->deleteLater();
    download_reply_ = nullptr;
  }
  if (download_timeout_ != nullptr) {
    download_timeout_->stop();
    download_timeout_->deleteLater();
    download_timeout_ = nullptr;
  }
}

void UpdateService::FinishDownload(UpdateDownloadResult result, bool cleanup) {
  StopDownloadAttempt();
  download_direct_fallback_.clear();
  if (download_file_ != nullptr) {
    download_file_->close();
    delete download_file_;
    download_file_ = nullptr;
  }
  delete download_hash_;
  download_hash_ = nullptr;

  download_progress_ = nullptr;
  const std::function<void(UpdateDownloadResult)> callback =
      std::move(download_callback_);
  download_callback_ = nullptr;
  if (cleanup) {
    CleanupDownloadFiles();
  }
  if (callback != nullptr) {
    callback(std::move(result));
  }
}

void UpdateService::FailDownload(const std::string& message, bool retry_direct) {
  if (retry_direct && !download_direct_fallback_.isEmpty()) {
    LogApp("加速下载失败，回退 GitHub：" + message);
    const QString direct_url = std::exchange(download_direct_fallback_, QString());
    StopDownloadAttempt();
    download_file_->close();
    if (download_file_->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      download_received_ = 0;
      download_hash_->reset();
      StartDownloadAttempt(direct_url);
      if (download_progress_) download_progress_(0, download_release_.asset.size);
      return;
    }
    FailDownload("无法重置更新包：" + download_file_->errorString().toStdString());
    return;
  }
  UpdateDownloadResult result;
  result.status = UpdateDownloadResult::Status::kFailed;
  result.error = message;
  LogApp("更新下载失败：" + message);
  FinishDownload(std::move(result), true);
}

void UpdateService::CleanupDownloadFiles() {
  if (!download_dir_.isEmpty()) {
    QDir(download_dir_).removeRecursively();
    download_dir_.clear();
  }
  download_path_.clear();
}

void UpdateService::CancelDownload() {
  if (download_callback_ == nullptr && download_reply_ == nullptr) {
    return;
  }
  LogApp("更新下载已取消");
  // 交给 FinishDownload 统一收尾，但这次不回调（取消不是失败）。
  download_callback_ = nullptr;
  UpdateDownloadResult result;
  result.status = UpdateDownloadResult::Status::kFailed;
  result.error = "更新已取消。";
  FinishDownload(std::move(result), true);
}

void UpdateService::StartApply(const QString& package_path,
                               const QString& payload_root,
                               bool installer,
                               const QString& profile,
                               std::function<void(UpdateApplyResult)> callback) {
  if (apply_timer_ != nullptr && apply_timer_->isActive()) {
    UpdateApplyResult result;
    result.error = "更新程序已在启动中。";
    if (callback) callback(std::move(result));
    return;
  }
  const auto fail = [&callback](const std::string& message) {
    UpdateApplyResult result;
    result.error = message;
    if (callback) callback(std::move(result));
  };
  const QFileInfo package_info(package_path);
  const QString directory = package_info.absolutePath();
  const QString script_path = QDir(directory).filePath("ApplyUpdate.ps1");

  QFile script_file(script_path);
  if (!script_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    fail("无法写入更新脚本：" + script_file.errorString().toStdString() + "（" +
         directory.toStdString() + "）");
    return;
  }
  const QByteArray script(kUpdateApplyScript,
                          static_cast<int>(sizeof(kUpdateApplyScript) - 1));
  if (script_file.write(script) != script.size()) {
    fail("更新脚本写入不完整。");
    return;
  }
  script_file.close();

  // 测试钩子：把替换目标指向一个沙盒目录，避免验证时真的覆盖构建产物。
  QString target = qEnvironmentVariable("GRANCYPHER_UPDATE_TARGET");
  if (target.isEmpty()) {
    target = QDir(QCoreApplication::applicationDirPath()).absolutePath();
  }
  target = QDir::toNativeSeparators(QDir(target).absolutePath());
  while (target.endsWith('/')) {
    target.chop(1);
  }
  QString payload = payload_root;
  if (!payload.isEmpty()) {
    payload = QDir::toNativeSeparators(QDir(payload).absolutePath());
  }

  QJsonObject plan;
  plan.insert("Pid", static_cast<double>(QCoreApplication::applicationPid()));
  plan.insert("Target", target);
  plan.insert("Package", QDir::toNativeSeparators(package_info.absoluteFilePath()));
  plan.insert("Installer", installer);
  plan.insert("Profile", profile);
  plan.insert("Executable", QString::fromLatin1(kReleaseExecutable));
  plan.insert("PreviousExecutable", OriginalExecutableName());
  plan.insert("RunningExecutable", QFileInfo(QCoreApplication::applicationFilePath()).fileName());
  plan.insert("Payload", payload);

  QFile plan_file(QDir(directory).filePath("plan.json"));
  if (!plan_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    fail("无法写入更新计划：" + plan_file.errorString().toStdString());
    return;
  }
  const QByteArray plan_json =
      QJsonDocument(plan).toJson(QJsonDocument::Compact);
  if (plan_file.write(plan_json) != plan_json.size()) {
    fail("更新计划写入不完整。");
    return;
  }
  plan_file.close();

  QFile::remove(QDir(directory).filePath("ready.flag"));
  QFile::remove(QDir(directory).filePath("update-error.log"));

  const QString powershell =
      QDir(qEnvironmentVariable("SystemRoot", QStringLiteral("C:/Windows")))
          .filePath(QStringLiteral(
              "System32/WindowsPowerShell/v1.0/powershell.exe"));
  if (!QFileInfo::exists(powershell)) {
    fail("找不到系统 PowerShell，无法安装更新。");
    return;
  }
  QString command = QStringLiteral("& '") +
                    QString(script_path).replace(QLatin1Char('\''),
                                                 QStringLiteral("''")) +
                    QLatin1Char('\'');
  const QByteArray utf16(reinterpret_cast<const char*>(command.utf16()),
                         command.size() * 2);
  const QStringList arguments = {
      QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
      QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
      QStringLiteral("-EncodedCommand"), QString::fromLatin1(utf16.toBase64())};

  qint64 pid = 0;
  if (!QProcess::startDetached(powershell, arguments, directory, &pid)) {
    fail("无法启动更新程序（PowerShell）。");
    return;
  }
  LogApp("已启动更新脚本（pid " + std::to_string(pid) + "）：" +
         directory.toStdString());

  // 脚本一开头就写 ready.flag；出现说明 plan.json 已被读走，可以退出。
  // 用定时器而不是 sleep：Windows 上拉 PowerShell 可能要几秒，阻塞
  // UI 线程会让窗口假死，用户还可能因此点关闭。
  apply_ready_path_ = QDir(directory).filePath("ready.flag");
  apply_directory_ = directory;
  apply_ticks_ = 0;
  apply_callback_ = std::move(callback);
  if (apply_timer_ == nullptr) {
    apply_timer_ = new QTimer(this);
    apply_timer_->setInterval(50);
    QObject::connect(apply_timer_, &QTimer::timeout, this,
                     &UpdateService::PollApplyReady);
  }
  apply_timer_->start();
}

void UpdateService::PollApplyReady() {
  if (QFile::exists(apply_ready_path_)) {
    UpdateApplyResult result;
    result.started = true;
    LogApp("更新脚本已就绪，等待本程序退出");
    FinishApply(std::move(result));
    return;
  }
  if (++apply_ticks_ > 200) {  // 50ms × 200 ≈ 10 秒
    UpdateApplyResult result;
    result.error = "启动更新程序超时。更新文件保留在：" +
                   apply_directory_.toStdString();
    FinishApply(std::move(result));
  }
}

void UpdateService::FinishApply(UpdateApplyResult result) {
  if (apply_timer_ != nullptr) {
    apply_timer_->stop();
  }
  apply_ticks_ = 0;
  apply_ready_path_.clear();
  apply_directory_.clear();
  // 回调可能关闭主窗口并销毁本对象；它又是从定时器信号里来的，不能在
  // 信号处理过程中直接析构自己，挪到下一轮事件循环。
  std::function<void(UpdateApplyResult)> callback = std::move(apply_callback_);
  apply_callback_ = nullptr;
  if (callback) {
    QTimer::singleShot(0, this,
                       [callback = std::move(callback),
                        result = std::move(result)]() mutable {
                         callback(std::move(result));
                       });
  }
}

}  // namespace grancypher
