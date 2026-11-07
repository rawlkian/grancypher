// Copyright 2026 Grancypher. All rights reserved.
//
// K2：更新包（Portable zip）的校验规则。对应旧版
// `UpdateService.ExtractPortable` 里的两道检查：
//
//   1. 包里必须恰好有一个「主程序 exe」，路径前缀之外的文件一律拒；
//   2. 相对路径不能逃出安装目录、不能覆盖用户数据、不能是符号链接。
//
// 这里只做纯逻辑（条目列表进、结论出），解压本身在 `host/update_service.cc`
// 用 QZipReader 完成。这样规则可以单测，不必构造真实 zip。

#ifndef GRANCYPHER_CORE_UPDATE_PACKAGE_H_
#define GRANCYPHER_CORE_UPDATE_PACKAGE_H_

#include <string>
#include <vector>

namespace grancypher {

struct PayloadEntry {
  // zip 里的路径，允许 '\\' 或 '/'；校验时会统一成 '/'。
  std::string name;
  long long size = 0;
  bool is_dir = false;
  bool is_symlink = false;
};

// 校验整份包。通过时 |prefix| 是主程序所在目录（含末尾 '/'，根目录为空），
// 解压后应以它为根。
//
// |executable_name| 是当前运行的程序文件名（例如 "grancypher_qt.exe"）：
// 包里的主程序必须同名，避免把别的产品的包装进来。
bool ValidateUpdatePayload(const std::vector<PayloadEntry>& entries,
                           const std::string& executable_name,
                           std::string* prefix,
                           std::string* error);

// 单条相对路径是否安全（不含「必须位于 prefix 下」这一条）。
bool IsSafePayloadPath(const std::string& name, std::string* error);

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_UPDATE_PACKAGE_H_
