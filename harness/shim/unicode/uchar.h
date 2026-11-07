// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：unicode/uchar.h。
//
// 这里只实现 core 用到的两个谓词。真实 ICU 有一整套 Unicode 字符数据库；
// 垫片按区段做近似判断，覆盖拉丁、希腊、西里尔、CJK、假名、谚文。
//
// **已知局限（必须记住）**：这不是完整的 Unicode 数据。若单测里出现生僻字
// （例如某些符号区或组合字符），垫片可能与真实 ICU 结论不同。core 的名称
// 校验测试目前只用 ASCII + 常规汉字，落在覆盖范围内。

#ifndef GC_SHIM_UNICODE_UCHAR_H_
#define GC_SHIM_UNICODE_UCHAR_H_

#include <cstdint>

using UChar32 = int32_t;

inline bool u_iscntrl(UChar32 c) {
  // C0 控制符、DEL、C1 控制符。与 ICU 一致。
  return (c >= 0x00 && c <= 0x1F) || (c >= 0x7F && c <= 0x9F);
}

inline bool u_isalnum(UChar32 c) {
  if (c < 0) {
    return false;
  }
  // ASCII
  if (c < 0x80) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
           (c >= 'a' && c <= 'z');
  }
  // 拉丁补充 / 扩展 / 希腊 / 西里尔 / 亚美尼亚 / 希伯来 / 阿拉伯 …
  if (c <= 0x024F) {
    return true;
  }
  // 希腊与科普特、西里尔补充
  if (c >= 0x0370 && c <= 0x052F) {
    return true;
  }
  // CJK 部首、假名、注音、谚文、CJK 统一表意文字
  if (c >= 0x3040 && c <= 0x30FF) {
    return true;  // 平假名 / 片假名
  }
  if (c >= 0x3400 && c <= 0x4DBF) {
    return true;  // CJK 扩展 A
  }
  if (c >= 0x4E00 && c <= 0x9FFF) {
    return true;  // CJK 统一表意文字
  }
  if (c >= 0xAC00 && c <= 0xD7A3) {
    return true;  // 谚文音节
  }
  if (c >= 0xF900 && c <= 0xFAFF) {
    return true;  // CJK 兼容表意文字
  }
  if (c >= 0xFF10 && c <= 0xFF19) {
    return true;  // 全角数字
  }
  if (c >= 0xFF21 && c <= 0xFF3A) {
    return true;  // 全角大写
  }
  if (c >= 0xFF41 && c <= 0xFF5A) {
    return true;  // 全角小写
  }
  if (c >= 0x20000 && c <= 0x2FA1F) {
    return true;  // CJK 扩展 B 及以后
  }
  return false;
}

#endif  // GC_SHIM_UNICODE_UCHAR_H_
