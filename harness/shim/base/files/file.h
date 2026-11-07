// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base/files/file.h。
//
// 只实现 core 用到的那一小撮：构造即打开、IsValid、GetPlatformFile、关闭时
// 释放。重点在 GetPlatformFile() —— profile_manager 拿它去调 LockFile，
// 所以这里必须返回真正的 HANDLE，不能是伪造的 fd。

#ifndef GC_SHIM_BASE_FILES_FILE_H_
#define GC_SHIM_BASE_FILES_FILE_H_

#include <windows.h>

#include <cstdint>
#include <string>

#include "base/files/file_path.h"

namespace base {

class File {
 public:
  using PlatformFile = HANDLE;

  enum Flags {
    FLAG_OPEN = 1 << 0,
    FLAG_CREATE = 1 << 1,
    FLAG_OPEN_ALWAYS = 1 << 2,
    FLAG_CREATE_ALWAYS = 1 << 3,
    FLAG_READ = 1 << 4,
    FLAG_WRITE = 1 << 5,
    FLAG_APPEND = 1 << 6,
  };

  File();
  File(const FilePath& path, uint32_t flags);
  File(File&& other) noexcept;
  File& operator=(File&& other) noexcept;
  File(const File&) = delete;
  File& operator=(const File&) = delete;
  ~File();

  bool IsValid() const { return handle_ != INVALID_HANDLE_VALUE; }
  PlatformFile GetPlatformFile() const { return handle_; }

  void Close();

  int64_t GetLength() const;
  bool SetLength(int64_t length);

 private:
  HANDLE handle_ = INVALID_HANDLE_VALUE;
};

}  // namespace base

#endif  // GC_SHIM_BASE_FILES_FILE_H_
