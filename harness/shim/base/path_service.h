// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base/path_service.h。

#ifndef GC_SHIM_BASE_PATH_SERVICE_H_
#define GC_SHIM_BASE_PATH_SERVICE_H_

#include "base/files/file_path.h"

namespace base {

class PathService {
 public:
  // 解析失败返回 false，且不修改 result。
  static bool Get(int key, FilePath* result);
};

}  // namespace base

#endif  // GC_SHIM_BASE_PATH_SERVICE_H_
