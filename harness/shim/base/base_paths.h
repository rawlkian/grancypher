// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base/base_paths.h。
//
// 只列 core 用到的三个 key。真实 Chromium 里这是一长串枚举，且值由
// base_paths_win.cc 决定；这里保持"key 是整数、由 PathService 解析"的形状。

#ifndef GC_SHIM_BASE_BASE_PATHS_H_
#define GC_SHIM_BASE_BASE_PATHS_H_

namespace base {

enum BasePathKey {
  PATH_START = 0,
  DIR_CURRENT = PATH_START,  // 进程当前工作目录
  DIR_EXE,                   // 可执行文件所在目录
  DIR_LOCAL_APP_DATA,        // %LOCALAPPDATA%
  DIR_APP_DATA,              // %APPDATA%（漫游）
  PATH_END
};

}  // namespace base

#endif  // GC_SHIM_BASE_BASE_PATHS_H_
