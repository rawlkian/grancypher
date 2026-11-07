// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base/strings/string_util.h。
//
// core 只用到 TrimWhitespaceASCII。注意 Chromium 里它返回的是 **StringPiece**
// （即视图，指向原缓冲区），不是新字符串。core 的调用点写成
// `std::string(base::TrimWhitespaceASCII(...))` 正是为了拷出来，垫片必须
// 同样返回视图，否则那次拷贝就成了无意义的摆设。

#ifndef GC_SHIM_BASE_STRINGS_STRING_UTIL_H_
#define GC_SHIM_BASE_STRINGS_STRING_UTIL_H_

#include <string>
#include <string_view>

namespace base {

enum TrimPositions {
  TRIM_NONE = 0,
  TRIM_LEADING = 1 << 0,
  TRIM_TRAILING = 1 << 1,
  TRIM_ALL = TRIM_LEADING | TRIM_TRAILING,
};

std::string_view TrimWhitespaceASCII(std::string_view input,
                                     TrimPositions positions);

// 大小写不敏感的相等比较（仅 ASCII）。
bool EqualsCaseInsensitiveASCII(std::string_view a, std::string_view b);

}  // namespace base

#endif  // GC_SHIM_BASE_STRINGS_STRING_UTIL_H_
