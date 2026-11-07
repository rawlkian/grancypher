// Copyright 2026 Grancypher. All rights reserved.
//
// L3 环境报告的宿主侧：采集 Windows / Qt / 磁盘 / 当前配置，调用 core 的
// 纯逻辑生成 txt + json，写到 %TEMP%\Grancypher-Diagnostics。
// 不读注册表里的凭据，不碰 Cookies，不修改设置。

#ifndef GRANCYPHER_HOST_ENVIRONMENT_REPORT_HOST_H_
#define GRANCYPHER_HOST_ENVIRONMENT_REPORT_HOST_H_

#include <string>
#include <functional>

#include <QtCore/QString>

#include "grancypher/core/app_settings.h"
#include "grancypher/core/environment_report.h"

namespace grancypher {

// Asynchronous, bounded browser-level SystemInfo query. Completion is delivered
// on the receiver's thread and cancelled when the receiver is destroyed.
void CollectRuntimeGraphicsCheck(int port, QObject* receiver,
    std::function<void(EnvironmentCheck)> done);

struct EnvironmentReportContext {
  const AppSettings* settings = nullptr;
  std::string app_version;
  std::string qt_version;
  std::string cef_version;
  std::string profile_name;
  std::string profile_directory;
  std::string data_directory;
  std::string log_path;
  std::vector<EnvironmentCheck> network_checks;
};

// 成功时写 |text_path| / |json_path|，返回 true。失败时 |error| 是中文原因。
bool WriteEnvironmentReport(const EnvironmentReportContext& context,
                            QString* text_path,
                            QString* json_path,
                            QString* error);

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_ENVIRONMENT_REPORT_HOST_H_
