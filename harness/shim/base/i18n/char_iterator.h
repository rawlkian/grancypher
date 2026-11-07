// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base/i18n/char_iterator.h。
//
// UTF8CharIterator 逐码点遍历 UTF-8 字符串。core 用它做名称校验，所以必须
// 正确处理多字节序列（一个汉字算一个字符，不是三个）。

#ifndef GC_SHIM_BASE_I18N_CHAR_ITERATOR_H_
#define GC_SHIM_BASE_I18N_CHAR_ITERATOR_H_

#include <cstddef>
#include <string_view>

#include "unicode/uchar.h"

namespace base {
namespace i18n {

class UTF8CharIterator {
 public:
  explicit UTF8CharIterator(std::string_view str) : str_(str) {
    DecodeCurrent();
  }

  bool end() const { return pos_ >= str_.size(); }
  UChar32 get() const { return current_; }

  // 当前码点起始字节在字符串中的偏移。
  size_t array_pos() const { return pos_; }

  void Advance() {
    if (end()) {
      return;
    }
    pos_ += char_length_;
    DecodeCurrent();
  }

 private:
  void DecodeCurrent() {
    if (pos_ >= str_.size()) {
      current_ = 0;
      char_length_ = 0;
      return;
    }
    const unsigned char c = static_cast<unsigned char>(str_[pos_]);
    UChar32 cp = 0;
    size_t len = 1;
    if (c < 0x80) {
      cp = c;
    } else if ((c & 0xE0) == 0xC0) {
      cp = c & 0x1F;
      len = 2;
    } else if ((c & 0xF0) == 0xE0) {
      cp = c & 0x0F;
      len = 3;
    } else if ((c & 0xF8) == 0xF0) {
      cp = c & 0x07;
      len = 4;
    } else {
      // 非法起始字节：当作单字节替换字符前进，保证一定能走到 end()。
      cp = 0xFFFD;
      len = 1;
    }
    if (pos_ + len > str_.size()) {
      cp = 0xFFFD;
      len = 1;
    } else {
      for (size_t i = 1; i < len; ++i) {
        const unsigned char cc = static_cast<unsigned char>(str_[pos_ + i]);
        if ((cc & 0xC0) != 0x80) {
          cp = 0xFFFD;
          len = i;
          break;
        }
        cp = (cp << 6) | (cc & 0x3F);
      }
    }
    current_ = cp;
    char_length_ = len;
  }

  std::string_view str_;
  size_t pos_ = 0;
  size_t char_length_ = 0;
  UChar32 current_ = 0;
};

}  // namespace i18n
}  // namespace base

#endif  // GC_SHIM_BASE_I18N_CHAR_ITERATOR_H_
