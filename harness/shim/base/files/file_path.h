// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base::FilePath（Windows 语义，StringType = std::wstring）。
//
// 刻意保持「不规范化」的行为：Append 只在需要时补一个 '\\'，不会把已有的
// '/' 改掉。真实 Chromium 就是这样，所以 C:/a 上 Append("b") 得到的是
// "C:/a\b"（混合分隔符）。如果垫片"贴心地"帮忙规范化，就会掩盖真实构建里
// 才会暴露的路径比较问题。

#ifndef GC_SHIM_BASE_FILE_PATH_H_
#define GC_SHIM_BASE_FILE_PATH_H_

#include <string>
#include <string_view>
#include <utility>

#include "build/build_config.h"

namespace base {

class FilePath {
 public:
  using StringType = std::wstring;
  using CharType = wchar_t;

  FilePath() = default;
  explicit FilePath(StringType path) : path_(std::move(path)) {}
  explicit FilePath(const CharType* path) : path_(path ? path : L"") {}

  const StringType& value() const { return path_; }
  bool empty() const { return path_.empty(); }
  void clear() { path_.clear(); }

  static bool IsSeparator(CharType c) { return c == L'/' || c == L'\\'; }

  bool IsAbsolute() const {
    if (path_.size() >= 2 && path_[1] == L':') {
      return true;  // C:
    }
    if (!path_.empty() && IsSeparator(path_[0])) {
      return true;  // \server 或 \dir
    }
    return false;
  }

  FilePath Append(const StringType& component) const {
    if (component.empty()) {
      return *this;
    }
    if (path_.empty()) {
      return FilePath(component);
    }
    StringType out = path_;
    if (!IsSeparator(out.back())) {
      out.push_back(L'\\');
    }
    size_t start = 0;
    while (start < component.size() && IsSeparator(component[start])) {
      ++start;
    }
    out.append(component, start, StringType::npos);
    return FilePath(std::move(out));
  }

  FilePath Append(const FilePath& component) const {
    return Append(component.value());
  }

  FilePath AppendASCII(std::string_view component) const {
    return Append(Utf8ToWide(component));
  }

  FilePath DirName() const {
    size_t end = path_.size();
    while (end > 0 && IsSeparator(path_[end - 1])) {
      --end;
    }
    size_t pos = end;
    while (pos > 0 && !IsSeparator(path_[pos - 1])) {
      --pos;
    }
    if (pos == 0) {
      return FilePath();
    }
    return FilePath(path_.substr(0, pos));
  }

  FilePath BaseName() const {
    size_t end = path_.size();
    while (end > 0 && IsSeparator(path_[end - 1])) {
      --end;
    }
    size_t pos = end;
    while (pos > 0 && !IsSeparator(path_[pos - 1])) {
      --pos;
    }
    return FilePath(path_.substr(pos, end - pos));
  }

  FilePath& StripTrailingSeparators() {
    while (path_.size() > 1 && IsSeparator(path_.back())) {
      path_.pop_back();
    }
    return *this;
  }

  // 把 |child| 表示成相对本路径的路径。与 Chromium 一致：必须是本路径的
  // 后代（大小写敏感比较，分隔符边界必须对齐），否则返回 false。
  bool AppendRelativePath(const FilePath& child, FilePath* path) const {
    if (path == nullptr) {
      return false;
    }
    StringType base = path_;
    StringType other = child.path_;
    while (!base.empty() && IsSeparator(base.back())) {
      base.pop_back();
    }
    while (!other.empty() && IsSeparator(other.back())) {
      other.pop_back();
    }
    if (other.size() <= base.size()) {
      return false;
    }
    if (other.compare(0, base.size(), base) != 0) {
      return false;
    }
    if (!IsSeparator(other[base.size()])) {
      return false;
    }
    StringType relative = other.substr(base.size());
    size_t start = 0;
    while (start < relative.size() && IsSeparator(relative[start])) {
      ++start;
    }
    if (start == relative.size()) {
      return false;
    }
    *path = FilePath(relative.substr(start));
    return true;
  }

  std::string AsUTF8Unsafe() const { return WideToUtf8(path_); }
  static FilePath FromUTF8Unsafe(std::string_view utf8) {
    return FilePath(Utf8ToWide(utf8));
  }

  bool operator==(const FilePath& other) const { return path_ == other.path_; }
  bool operator!=(const FilePath& other) const { return path_ != other.path_; }
  bool operator<(const FilePath& other) const { return path_ < other.path_; }

  static std::wstring Utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) {
      return std::wstring();
    }
    const int size = ::MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(size), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
                          static_cast<int>(utf8.size()), out.data(), size);
    return out;
  }

  static std::string WideToUtf8(std::wstring_view wide) {
    if (wide.empty()) {
      return std::string();
    }
    const int size = ::WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0,
        nullptr, nullptr);
    std::string out(static_cast<size_t>(size), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, wide.data(),
                          static_cast<int>(wide.size()), out.data(), size,
                          nullptr, nullptr);
    return out;
  }

 private:
  StringType path_;
};

}  // namespace base

#endif  // GC_SHIM_BASE_FILE_PATH_H_
