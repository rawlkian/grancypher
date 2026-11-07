// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base/logging.h。
//
// core 五个模块目前只 include 了它、没有真正调用 LOG/CHECK，所以这里只需要
// 存在即可。真要用时打到 stderr，不做崩溃（垫片不该改变被测代码的行为）。

#ifndef GC_SHIM_BASE_LOGGING_H_
#define GC_SHIM_BASE_LOGGING_H_

#include <cstdio>

namespace logging {
enum LogSeverity { LOG_INFO, LOG_WARNING, LOG_ERROR, LOG_FATAL };
}  // namespace logging

#define GC_SHIM_LOG_IMPL(sev, msg) \
  std::fprintf(stderr, "[%s] %s\n", sev, (msg))

#define LOG(severity) GC_SHIM_LOG_IMPL(#severity, "")
#define DLOG(severity) GC_SHIM_LOG_IMPL(#severity, "")
#define CHECK(cond) ((void)(cond))
#define DCHECK(cond) ((void)(cond))
#define CHECK_EQ(a, b) ((void)(a), (void)(b))
#define CHECK_NE(a, b) ((void)(a), (void)(b))
#define CHECK_LT(a, b) ((void)(a), (void)(b))
#define NOTREACHED() ((void)0)

#endif  // GC_SHIM_BASE_LOGGING_H_
