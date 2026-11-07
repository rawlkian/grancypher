// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base/files/file_enumerator.h。
//
// core 用它枚举配置目录下的 settings.*.json / *.location.json / 子目录。
// 注意 Chromium 的 Next() 返回的是**完整路径**（root 拼上文件名），而不是
// 文件名——profile_manager 里 `path.BaseName()` 的用法依赖这一点。

#ifndef GC_SHIM_BASE_FILES_FILE_ENUMERATOR_H_
#define GC_SHIM_BASE_FILES_FILE_ENUMERATOR_H_

#include <string>
#include <vector>

#include "base/files/file_path.h"

namespace base {

class FileEnumerator {
 public:
  enum FileType {
    FILES = 1 << 0,
    DIRECTORIES = 1 << 1,
  };

  FileEnumerator(const FilePath& root_path, bool recursive, int file_type);
  FileEnumerator(const FilePath& root_path,
                 bool recursive,
                 int file_type,
                 const FilePath::StringType& pattern);
  ~FileEnumerator();

  FileEnumerator(const FileEnumerator&) = delete;
  FileEnumerator& operator=(const FileEnumerator&) = delete;

  // 没有下一个时返回空 FilePath（core 的循环条件正是 !path.empty()）。
  FilePath Next();

  bool IsDirectory() const { return current_is_directory_; }

 private:
  void Collect(const FilePath& directory);

  bool recursive_;
  int file_type_;
  FilePath::StringType pattern_;
  std::vector<FilePath> entries_;
  std::vector<bool> is_directory_;
  size_t index_ = 0;
  bool current_is_directory_ = false;
};

}  // namespace base

#endif  // GC_SHIM_BASE_FILES_FILE_ENUMERATOR_H_
