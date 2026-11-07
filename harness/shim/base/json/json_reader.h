// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base/json/json_reader.h。
//
// 一个真正的 RFC 8259 递归下降解析器，不是"能骗过编译器"的空壳——因为
// app_settings 的磁盘契约测试要靠它把旧版写出来的 JSON 读成 Value 再比对。
//
// 与 Chromium 对齐的关键点：数字没有小数点/指数、且落在 int32 范围内时，
// 解析成 INT；否则解析成 DOUBLE。这条规则决定了 FindInt / FindDouble 的
// 命中结果，进而决定 ReadInt 的降级分支走不走得到。

#ifndef GC_SHIM_BASE_JSON_JSON_READER_H_
#define GC_SHIM_BASE_JSON_JSON_READER_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/values.h"

namespace base {

// Chromium 里这些是位标志，Read 时用来放宽/收紧语法。core 只用到 RFC。
enum JSONParserOptions {
  JSON_PARSE_RFC = 0,
  JSON_PARSE_CHROMIUM_EXTENSIONS = 1 << 0,
  JSON_ALLOW_TRAILING_COMMAS = 1 << 1,
};

class JSONReader {
 public:
  static std::optional<Value> Read(std::string_view json, int options = 0);
  static std::optional<Value::Dict> ReadDict(std::string_view json,
                                             int options = 0);
  static std::optional<Value::List> ReadList(std::string_view json,
                                             int options = 0);
};

}  // namespace base

#endif  // GC_SHIM_BASE_JSON_JSON_READER_H_
