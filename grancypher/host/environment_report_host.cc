// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/browser_cdp.h"
#include "grancypher/host/environment_report_host.h"

#include <cstdint>
#include <memory>
#include <vector>

#include <QtCore/QByteArray>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QOperatingSystemVersion>
#include <QtCore/QStandardPaths>
#include <QtCore/QStorageInfo>
#include <QtCore/QSysInfo>
#include <QtCore/QString>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QThread>

#include "grancypher/core/environment_report.h"
#include "grancypher/host/network_config_win.h"
#include "grancypher/host/ui_localization.h"
#include "grancypher/core/localization.h"

namespace grancypher {
namespace {

std::string ProxyModeName(ProxyMode mode) {
  switch (mode) {
    case ProxyMode::kSystem:
      return "System（跟随系统）";
    case ProxyMode::kDirect:
      return "Direct（直接连接）";
    case ProxyMode::kManual:
      return "Manual（手动）";
    case ProxyMode::kPac:
      return "Pac（脚本）";
  }
  return "未知";
}

std::string UserAgentModeName(BrowserUserAgentMode mode) {
  switch (mode) {
    case BrowserUserAgentMode::kDefault:
      return "默认";
    case BrowserUserAgentMode::kAndroidChrome:
      return "Android Chrome";
    case BrowserUserAgentMode::kIosSafari:
      return "iOS Safari";
  }
  return "未知";
}

std::string GraphicsBackendName(BrowserGraphicsBackend backend) {
  switch (backend) {
    case BrowserGraphicsBackend::kDefault:
      return "默认（内核自选）";
    case BrowserGraphicsBackend::kDirect3D11:
      return "Direct3D 11";
    case BrowserGraphicsBackend::kOpenGL:
      return "OpenGL";
  }
  return "未知";
}

bool WriteUtf8BomFile(const QString& path,
                      const std::string& payload,
                      QString* error) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    *error = path + "：" + file.errorString();
    return false;
  }
  const QByteArray bom("\xEF\xBB\xBF", 3);
  const QByteArray body = QByteArray::fromStdString(payload);
  if (file.write(bom) != bom.size() || file.write(body) != body.size()) {
    *error = path + "：写入不完整（" + file.errorString() + "）";
    return false;
  }
  if (!file.flush()) {
    *error = path + "：" + file.errorString();
    return false;
  }
  return true;
}

}  // namespace

void CollectRuntimeGraphicsCheck(int port, QObject* receiver,
    std::function<void(EnvironmentCheck)> done) {
  auto result = std::make_shared<EnvironmentCheck>(EnvironmentCheck{
      "图形", "实际 GPU 渲染状态", "WARN", "未能读取内核 GPU 状态。",
      "请查看 chrome://gpu；设置开关不代表硬件加速实际生效。"});
  auto* worker = QThread::create([port, result] {
    BrowserCdp cdp;
    std::string json, error;
    if (port <= 0 || !cdp.Connect(port, &error, 2000) ||
        !cdp.Call("SystemInfo.getInfo", "{}", &json, &error, 3000)) return;
    const auto root = QJsonDocument::fromJson(QByteArray::fromStdString(json)).object();
    const auto gpu = root.value("result").toObject().value("gpu").toObject();
    const auto features = gpu.value("featureStatus").toObject();
    const auto aux = gpu.value("auxAttributes").toObject();
    const QString renderer = aux.value("glRenderer").toString();
    if (features.isEmpty()) return;
    result->detail = "gpu_compositing=" + features.value("gpu_compositing").toString().toStdString()
        + "; 2d_canvas=" + features.value("2d_canvas").toString().toStdString()
        + "; webgl=" + features.value("webgl").toString().toStdString()
        + "; rasterization=" + features.value("rasterization").toString().toStdString()
        + "; glRenderer=" + renderer.toStdString();
    // GPU-process existence alone is not proof of hardware rendering (SwiftShader).
    const bool hardware = features.value("gpu_compositing").toString() == "enabled" &&
        !renderer.isEmpty() && renderer.compare("Disabled", Qt::CaseInsensitive) != 0 &&
        !renderer.contains("SwiftShader", Qt::CaseInsensitive) &&
        !renderer.contains("software", Qt::CaseInsensitive) &&
        !renderer.contains("Microsoft Basic Render", Qt::CaseInsensitive);
    if (hardware) {
      result->status = "PASS";
      result->advice.clear();
    } else {
      result->advice = "内核未确认硬件合成。检查硬件加速开关并重启；若已开启，"
          "对照自动、Direct3D 11、OpenGL 后端及显卡驱动。";
    }
  });
  QObject::connect(worker, &QThread::finished, receiver,
      [result, done = std::move(done)] { done(*result); });
  QObject::connect(worker, &QThread::finished, worker, &QObject::deleteLater);
  worker->start();
}

bool WriteEnvironmentReport(const EnvironmentReportContext& context,
                            QString* text_path,
                            QString* json_path,
                            QString* error) {
  error->clear();
  text_path->clear();
  json_path->clear();
  if (context.settings == nullptr) {
    *error = "没有设置对象，无法生成报告。";
    return false;
  }

  EnvironmentReportInput input;
  input.app_version = context.app_version;
  input.qt_version = context.qt_version;
  input.cef_version = context.cef_version;
  input.profile_name = context.profile_name;
  input.profile_directory = context.profile_directory;
  input.data_directory = context.data_directory;
  input.log_path = context.log_path;

  const QOperatingSystemVersion os = QOperatingSystemVersion::current();
  input.os_caption = QSysInfo::prettyProductName().toStdString();
  input.os_version = QStringLiteral("%1.%2.%3")
                         .arg(os.majorVersion())
                         .arg(os.minorVersion())
                         .arg(os.microVersion())
                         .toStdString();
  input.os_build = os.microVersion();
  input.os_arch = QSysInfo::currentCpuArchitecture().toStdString();
  input.process_bits = QSysInfo::WordSize;

  // 磁盘剩余取配置目录所在卷；目录还没建时退回数据根。
  QString disk_target = QString::fromStdString(context.profile_directory);
  if (disk_target.isEmpty()) {
    disk_target = QString::fromStdString(context.data_directory);
  }
  if (!disk_target.isEmpty()) {
    const QStorageInfo storage(disk_target);
    if (storage.isValid() && storage.isReady()) {
      const qint64 available = storage.bytesAvailable();
      const qint64 total = storage.bytesTotal();
      input.disk_free_bytes =
          available > 0 ? static_cast<std::uint64_t>(available) : 0;
      input.disk_total_bytes =
          total > 0 ? static_cast<std::uint64_t>(total) : 0;
    }
  }

  const AppSettings& settings = *context.settings;
  input.proxy_mode = Tr(ProxyModeName(settings.proxy_mode).c_str()).toStdString();
  input.proxy_configured =
      (settings.proxy_mode == ProxyMode::kManual && !settings.manual_proxy.empty()) ||
      (settings.proxy_mode == ProxyMode::kPac && !settings.pac_url.empty());
  input.user_agent_mode = Tr(UserAgentModeName(settings.user_agent_mode).c_str()).toStdString();
  input.user_agent_overridden =
      settings.user_agent_mode != BrowserUserAgentMode::kDefault;
  if (!settings.hardware_acceleration_enabled) {
    input.graphics_backend = Tr(
        "配置值：软件渲染（硬件加速已关闭，重启后生效）").toStdString();
  } else if (settings.graphics_backend != BrowserGraphicsBackend::kDefault ||
             !settings.graphics_adapter_id.empty() ||
             settings.prefer_high_performance_gpu) {
    const auto backend = settings.graphics_adapter_id.empty()
        ? settings.graphics_backend : BrowserGraphicsBackend::kDirect3D11;
    input.graphics_backend = Tr("配置值：").toStdString() +
        Tr(GraphicsBackendName(backend).c_str()).toStdString() +
        Tr("（实际状态见 GPU 检查）").toStdString();
    if (!settings.graphics_adapter_id.empty()) {
      input.graphics_backend += Tr("；指定显卡 ID：").toStdString() +
          settings.graphics_adapter_id;
    } else {
      input.graphics_backend += settings.prefer_high_performance_gpu
          ? Tr("；显卡偏好：高性能").toStdString()
          : Tr("；显卡偏好：自动").toStdString();
    }
  } else {
    input.graphics_backend = Tr("配置值：").toStdString() +
        Tr("内核默认（图形后端与渲染显卡由内核选择）").toStdString();
  }
  input.extension_count = static_cast<int>(settings.extension_folders.size());

  // 网卡与 DNS 是本次快照，排在各目标探测之前，与旧版脚本的顺序一致。
  std::vector<EnvironmentCheck> network_checks =
      CollectNetworkConfigurationChecks();
  network_checks.insert(network_checks.end(), context.network_checks.begin(),
                        context.network_checks.end());

  const QDateTime now = QDateTime::currentDateTime();
  EnvironmentReport report = BuildEnvironmentReport(
      input, now.toOffsetFromUtc(now.offsetFromUtc())
                .toString(Qt::ISODate)
                .toStdString(), network_checks);

  QString directory =
      QStandardPaths::writableLocation(QStandardPaths::TempLocation);
  if (directory.isEmpty()) {
    directory = QDir::tempPath();
  }
  directory += QStringLiteral("/Grancypher-Diagnostics");
  if (!QDir().mkpath(directory)) {
    *error = "无法创建报告目录：" + directory;
    return false;
  }

  const QString base_name =
      QStringLiteral("Grancypher-Diagnostics-") +
      now.toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
  const QString text_file = directory + "/" + base_name + ".txt";
  const QString json_file = directory + "/" + base_name + ".json";

  const auto language = UiLanguage();
  report.summary = Localize(report.summary, language);
  for (auto& check : report.checks) {
    // Profile names, paths and adapter names are user/system data.
    const bool preserve_detail = check.name == "当前配置" || check.name == "配置目录" ||
        check.name == "数据根目录" || check.name == "日志文件" || check.name == "活动网卡";
    if (!preserve_detail || check.detail == "未知")
      check.detail = Localize(check.detail, language);
    check.category = Localize(check.category, language);
    check.name = Localize(check.name, language);
    check.advice = Localize(check.advice, language);
  }
  std::string text = EnvironmentReportText(report, language);
  text += Tr("文本报告：").toStdString() + text_file.toStdString() + "\n";
  text += Tr("JSON 报告：").toStdString() + json_file.toStdString() + "\n";

  if (!WriteUtf8BomFile(text_file, text, error)) {
    return false;
  }
  if (!WriteUtf8BomFile(json_file, EnvironmentReportJson(report, language), error)) {
    QFile::remove(text_file);
    return false;
  }

  *text_path = text_file;
  *json_path = json_file;
  return true;
}

}  // namespace grancypher
