// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base/files/scoped_temp_dir.h。

#ifndef GC_SHIM_BASE_FILES_SCOPED_TEMP_DIR_H_
#define GC_SHIM_BASE_FILES_SCOPED_TEMP_DIR_H_

#include "base/files/file_path.h"

namespace base {

class ScopedTempDir {
 public:
  ScopedTempDir() = default;
  ~ScopedTempDir();

  ScopedTempDir(const ScopedTempDir&) = delete;
  ScopedTempDir& operator=(const ScopedTempDir&) = delete;

  bool CreateUniqueTempDir();
  bool CreateUniqueTempDirUnderPath(const FilePath& base_path);

  bool IsValid() const { return !path_.empty(); }
  const FilePath& GetPath() const { return path_; }

  // 交出去，析构时不再删除。
  FilePath Take();

 private:
  FilePath path_;
};

}  // namespace base

#endif  // GC_SHIM_BASE_FILES_SCOPED_TEMP_DIR_H_
