// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：build_config + 平台常量。
//
// 真实 Chromium 里 build_config.h 是 GN 生成的；这里按「Windows + GCC」
// 写死。IS_WIN 必须是 1，否则 profile_manager 的 LockFile 分支根本不会被
// 编译，而那条分支正是 Windows 上唯一要验证的租约实现。

#ifndef GC_SHIM_BASE_CONFIG_H_
#define GC_SHIM_BASE_CONFIG_H_

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>

#define IS_WIN 1
#define IS_POSIX 0
#define IS_LINUX 0
#define IS_MAC 0
#define IS_ANDROID 0
#define IS_CHROMEOS 0
#define IS_FUCHSIA 0

// Chromium 的 BUILDFLAG(X) 展开成 0/1；这里等价。
#define BUILDFLAG(x) (x)

#ifndef FILE_PATH_LITERAL
#define FILE_PATH_LITERAL(x) L##x
#endif

#endif  // GC_SHIM_BASE_CONFIG_H_
