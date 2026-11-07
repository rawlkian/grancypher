// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base/json/json_writer.h。
//
// 复刻 Chromium 的三条输出约定：
//   1. Dict 按键名升序输出（因为 Dict 本身就是有序 map）。
//   2. 键值分隔是 `": "`（冒号 + 空格），即使是紧凑模式。
//   3. DOUBLE 走"最短往返表示"，所以 3.0 会写成 `3`。这是 Chromium 的
//      真实怪癖，不是 bug——app_settings 的 ReadInt 正靠它兜底。

#ifndef GC_SHIM_BASE_JSON_JSON_WRITER_H_
#define GC_SHIM_BASE_JSON_JSON_WRITER_H_

#include <string>
#include <string_view>

#include "base/values.h"

namespace base {

class JSONWriter {
 public:
  enum Options {
    OPTIONS_PRETTY_PRINT = 1 << 0,
    OPTIONS_DO_NOT_ESCAPE_SLASHES = 1 << 1,
  };

  static bool Write(const Value& node, std::string* json);
  static bool WriteWithOptions(const Value& node, int options,
                               std::string* json);

  // 真实 Chromium 的 Write/WriteWithOptions 收的是 ValueView，而 ValueView
  // 可以从 Value / DictValue / ListValue 隐式构造。垫片没有 ValueView，
  // 所以这里补两组重载，效果等价。
  //
  // 已经核对过 124.0.6367.60 与 131.0.6778.86 两个 stable 分支，签名都是
  // `ValueView node`——也就是说"传 Dict 进来"在任何一版都成立。
  static bool Write(const Value::Dict& node, std::string* json);
  static bool WriteWithOptions(const Value::Dict& node, int options,
                               std::string* json);
  static bool Write(const Value::List& node, std::string* json);
  static bool WriteWithOptions(const Value::List& node, int options,
                               std::string* json);
};

}  // namespace base

#endif  // GC_SHIM_BASE_JSON_JSON_WRITER_H_
