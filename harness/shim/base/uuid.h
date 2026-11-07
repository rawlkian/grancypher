// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base/uuid.h。

#ifndef GC_SHIM_BASE_UUID_H_
#define GC_SHIM_BASE_UUID_H_

#include <cstdint>
#include <string>

namespace base {

class Uuid {
 public:
  static Uuid GenerateRandomV4();

  // 形如 "3f2504e0-4f89-41d3-9a0c-0305e82c3301"（小写、带连字符）。
  std::string AsLowercaseString() const;

 private:
  uint8_t bytes_[16] = {};
};

}  // namespace base

#endif  // GC_SHIM_BASE_UUID_H_
