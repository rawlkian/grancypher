// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base/rand_util.h。

#ifndef GC_SHIM_BASE_RAND_UTIL_H_
#define GC_SHIM_BASE_RAND_UTIL_H_

#include <cstdint>

namespace base {

// [min, max) 区间内的均匀随机整数，与 Chromium 语义一致（max 不含）。
int RandInt(int min, int max);

uint64_t RandUint64();

}  // namespace base

#endif  // GC_SHIM_BASE_RAND_UTIL_H_
