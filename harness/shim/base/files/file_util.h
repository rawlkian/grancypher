// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base/files/file_util.h。
//
// 全部走 Win32 API（CreateFileW / MoveFileExW / GetFileAttributesW …），
// 不做路径规范化——真实 Chromium 的 PathExists 也不规范化，它直接把
// 传进来的字符串丢给系统。垫片保持同样"不贴心"的行为。

#ifndef GC_SHIM_BASE_FILES_FILE_UTIL_H_
#define GC_SHIM_BASE_FILES_FILE_UTIL_H_

#include <string>
#include <string_view>

#include "base/files/file_path.h"

namespace base {

bool PathExists(const FilePath& path);
bool DirectoryExists(const FilePath& path);

// 成功返回 true 并把整个文件读进 contents。
bool ReadFileToString(const FilePath& path, std::string* contents);

// 返回写入的字节数；失败返回 -1（与 Chromium 一致）。
int WriteFile(const FilePath& filename, std::string_view data);

bool CreateDirectory(const FilePath& path);

// 删除文件（不删目录）。
bool DeleteFile(const FilePath& path);

// 改名/移动，允许跨卷失败（与 Chromium 一样不自动回退到 copy+delete）。
bool Move(const FilePath& from_path, const FilePath& to_path);

bool CopyFile(const FilePath& from_path, const FilePath& to_path);

// 文件大小；失败返回 -1。
int64_t GetFileSize(const FilePath& file_path);

// 递归删除目录（或删除单个文件）。目录不存在也返回 true（与 Chromium 一致）。
bool DeletePathRecursively(const FilePath& path);

// 用户主目录（%USERPROFILE%）。失败返回空路径。
FilePath GetHomeDir();

}  // namespace base

#endif  // GC_SHIM_BASE_FILES_FILE_UTIL_H_
