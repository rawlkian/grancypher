// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片的实现。全部集中在一个 .cc 里，方便用一条命令编译验证。
//
// 每一处都尽量贴着 Chromium 的真实实现写，并在关键处注明"为什么是这条
// 语义"。凡是无法确认的地方，宁可写成显式 TODO 也不猜。

#include "base/base_paths.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/path_service.h"
#include "base/rand_util.h"
#include "base/strings/string_util.h"
#include "base/uuid.h"
#include "base/values.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

// gtest 垫片的核心
#include "testing/gtest/include/gtest/gtest.h"

namespace base {

// ===========================================================================
// 文件工具
// ===========================================================================

namespace {

std::wstring JoinForWin(const FilePath& path) {
  return path.value();
}

}  // namespace

bool PathExists(const FilePath& path) {
  const DWORD attrs = ::GetFileAttributesW(JoinForWin(path).c_str());
  return attrs != INVALID_FILE_ATTRIBUTES;
}

bool DirectoryExists(const FilePath& path) {
  const DWORD attrs = ::GetFileAttributesW(JoinForWin(path).c_str());
  return attrs != INVALID_FILE_ATTRIBUTES &&
         (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool ReadFileToString(const FilePath& path, std::string* contents) {
  if (!contents) {
    return false;
  }
  HANDLE handle = ::CreateFileW(JoinForWin(path).c_str(), GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE |
                                    FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                                nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    return false;
  }
  LARGE_INTEGER size = {};
  if (!::GetFileSizeEx(handle, &size)) {
    ::CloseHandle(handle);
    return false;
  }
  std::string out;
  out.resize(static_cast<size_t>(size.QuadPart));
  size_t offset = 0;
  while (offset < out.size()) {
    DWORD read = 0;
    const DWORD want = static_cast<DWORD>(
        std::min<size_t>(out.size() - offset, 1u << 20));
    if (!::ReadFile(handle, out.data() + offset, want, &read, nullptr)) {
      ::CloseHandle(handle);
      return false;
    }
    if (read == 0) {
      break;
    }
    offset += read;
  }
  out.resize(offset);
  ::CloseHandle(handle);
  contents->swap(out);
  return true;
}

int WriteFile(const FilePath& filename, std::string_view data) {
  HANDLE handle = ::CreateFileW(JoinForWin(filename).c_str(), GENERIC_WRITE,
                                FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    return -1;
  }
  size_t offset = 0;
  while (offset < data.size()) {
    DWORD written = 0;
    const DWORD want = static_cast<DWORD>(
        std::min<size_t>(data.size() - offset, 1u << 20));
    if (!::WriteFile(handle, data.data() + offset, want, &written, nullptr)) {
      ::CloseHandle(handle);
      return -1;
    }
    offset += written;
  }
  ::CloseHandle(handle);
  return static_cast<int>(offset);
}

bool CreateDirectory(const FilePath& path) {
  if (path.empty()) {
    return false;
  }
  const std::wstring value = path.value();
  // 已经存在且是目录 → 成功（与 Chromium 的 CreateDirectory 一致）。
  if (::CreateDirectoryW(value.c_str(), nullptr)) {
    return true;
  }
  const DWORD error = ::GetLastError();
  if (error == ERROR_ALREADY_EXISTS) {
    return DirectoryExists(path);
  }
  // 逐级创建（Chromium 的 CreateDirectory 不递归，但 core 的调用点传的是
  // 已经存在的父目录下的子目录，这里仍然做一次父目录补建，避免测试里因为
  // 临时目录层级而假失败）。
  const FilePath parent = path.DirName();
  if (!parent.empty() && parent != path && !DirectoryExists(parent)) {
    if (!CreateDirectory(parent)) {
      return false;
    }
    return ::CreateDirectoryW(value.c_str(), nullptr) != 0 ||
           DirectoryExists(path);
  }
  return false;
}

bool DeleteFile(const FilePath& path) {
  // Chromium 的 DeleteFile 对目录返回 false（删目录要用 DeletePathRecursively）。
  if (DirectoryExists(path)) {
    return false;
  }
  if (::DeleteFileW(path.value().c_str())) {
    return true;
  }
  return ::GetLastError() == ERROR_FILE_NOT_FOUND;
}

bool Move(const FilePath& from_path, const FilePath& to_path) {
  // 关键：Chromium 的 MoveUnsafe 带 MOVEFILE_REPLACE_EXISTING
  // （base/files/file_util_win.cc）。少了它，"写临时文件再改名覆盖"这个
  // 模式在目标已存在时会直接失败——profile_manager 的原子写入正是这个模式。
  if (::MoveFileExW(from_path.value().c_str(), to_path.value().c_str(),
                    MOVEFILE_COPY_ALLOWED | MOVEFILE_REPLACE_EXISTING)) {
    return true;
  }
  return false;
}

bool CopyFile(const FilePath& from_path, const FilePath& to_path) {
  return ::CopyFileW(from_path.value().c_str(), to_path.value().c_str(),
                     /*bFailIfExists=*/FALSE) != 0;
}

int64_t GetFileSize(const FilePath& file_path) {
  WIN32_FILE_ATTRIBUTE_DATA data = {};
  if (!::GetFileAttributesExW(file_path.value().c_str(), GetFileExInfoStandard,
                              &data)) {
    return -1;
  }
  return (static_cast<int64_t>(data.nFileSizeHigh) << 32) |
         static_cast<int64_t>(data.nFileSizeLow);
}

namespace {

bool DeleteRecursivelyImpl(const std::wstring& path) {
  const DWORD attributes = ::GetFileAttributesW(path.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) {
    return ::GetLastError() == ERROR_FILE_NOT_FOUND ||
           ::GetLastError() == ERROR_PATH_NOT_FOUND;
  }
  if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
    if ((attributes & FILE_ATTRIBUTE_READONLY) != 0) {
      ::SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
    }
    return ::DeleteFileW(path.c_str()) != 0 ||
           ::GetLastError() == ERROR_FILE_NOT_FOUND;
  }
  if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
    // 链接本身按文件删除，绝不能跟进目标目录。
    return ::RemoveDirectoryW(path.c_str()) != 0;
  }
  const std::wstring pattern = path + L"\\*";
  WIN32_FIND_DATAW data = {};
  HANDLE find = ::FindFirstFileW(pattern.c_str(), &data);
  if (find != INVALID_HANDLE_VALUE) {
    bool ok = true;
    do {
      const std::wstring name = data.cFileName;
      if (name == L"." || name == L"..") {
        continue;
      }
      if (!DeleteRecursivelyImpl(path + L"\\" + name)) {
        ok = false;
      }
    } while (::FindNextFileW(find, &data));
    ::FindClose(find);
    if (!ok) {
      return false;
    }
  }
  if ((attributes & FILE_ATTRIBUTE_READONLY) != 0) {
    ::SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
  }
  return ::RemoveDirectoryW(path.c_str()) != 0 ||
         ::GetLastError() == ERROR_FILE_NOT_FOUND;
}

}  // namespace

bool DeletePathRecursively(const FilePath& path) {
  return DeleteRecursivelyImpl(path.value());
}

FilePath GetHomeDir() {
  wchar_t buffer[MAX_PATH + 1] = {};
  const DWORD length =
      ::GetEnvironmentVariableW(L"USERPROFILE", buffer, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return FilePath();
  }
  return FilePath(std::wstring(buffer, length));
}

// ===========================================================================
// File
// ===========================================================================

File::File() = default;
File::File(File&& other) noexcept : handle_(other.handle_) {
  other.handle_ = INVALID_HANDLE_VALUE;
}
File& File::operator=(File&& other) noexcept {
  if (this != &other) {
    Close();
    handle_ = other.handle_;
    other.handle_ = INVALID_HANDLE_VALUE;
  }
  return *this;
}
File::~File() {
  Close();
}

void File::Close() {
  if (handle_ != INVALID_HANDLE_VALUE) {
    ::CloseHandle(handle_);
    handle_ = INVALID_HANDLE_VALUE;
  }
}

File::File(const FilePath& path, uint32_t flags) {
  DWORD access = 0;
  if (flags & FLAG_READ) {
    access |= GENERIC_READ;
  }
  if (flags & FLAG_WRITE) {
    access |= GENERIC_WRITE;
  }
  DWORD disposition = 0;
  if (flags & FLAG_CREATE_ALWAYS) {
    disposition = CREATE_ALWAYS;
  } else if (flags & FLAG_OPEN_ALWAYS) {
    disposition = OPEN_ALWAYS;
  } else if (flags & FLAG_CREATE) {
    disposition = CREATE_NEW;
  } else {
    disposition = OPEN_EXISTING;
  }
  // 共享模式全部放开：锁是靠 LockFile 做的，不是靠句柄共享模式。
  // 这一点很重要——如果这里用 FILE_SHARE_READ only，第二个进程连打开都会
  // 失败，就测不出"独占租约与共享租约互斥"这个真实语义了。
  handle_ = ::CreateFileW(path.value().c_str(), access,
                          FILE_SHARE_READ | FILE_SHARE_WRITE |
                              FILE_SHARE_DELETE,
                          nullptr, disposition, FILE_ATTRIBUTE_NORMAL,
                          nullptr);
}

int64_t File::GetLength() const {
  LARGE_INTEGER size = {};
  if (handle_ == INVALID_HANDLE_VALUE || !::GetFileSizeEx(handle_, &size)) {
    return -1;
  }
  return size.QuadPart;
}

bool File::SetLength(int64_t length) {
  if (handle_ == INVALID_HANDLE_VALUE) {
    return false;
  }
  LARGE_INTEGER target = {};
  target.QuadPart = length;
  if (!::SetFilePointerEx(handle_, target, nullptr, FILE_BEGIN)) {
    return false;
  }
  return ::SetEndOfFile(handle_) != 0;
}

// ===========================================================================
// FileEnumerator
// ===========================================================================

namespace {

// 只支持 `*` 与 `?` 的简化通配符匹配——core 只用到 "settings.*.json" 和
// "*.location.json" 这两种形态。
bool WildcardMatch(const std::wstring& pattern, const std::wstring& text) {
  size_t p = 0;
  size_t t = 0;
  size_t star = std::wstring::npos;
  size_t mark = 0;
  while (t < text.size()) {
    if (p < pattern.size() &&
        (pattern[p] == L'?' || pattern[p] == text[t])) {
      ++p;
      ++t;
    } else if (p < pattern.size() && pattern[p] == L'*') {
      star = p++;
      mark = t;
    } else if (star != std::wstring::npos) {
      p = star + 1;
      t = ++mark;
    } else {
      return false;
    }
  }
  while (p < pattern.size() && pattern[p] == L'*') {
    ++p;
  }
  return p == pattern.size();
}

}  // namespace

FileEnumerator::FileEnumerator(const FilePath& root_path,
                               bool recursive,
                               int file_type)
    : recursive_(recursive), file_type_(file_type) {
  Collect(root_path);
}

FileEnumerator::FileEnumerator(const FilePath& root_path,
                               bool recursive,
                               int file_type,
                               const FilePath::StringType& pattern)
    : recursive_(recursive), file_type_(file_type), pattern_(pattern) {
  Collect(root_path);
}

FileEnumerator::~FileEnumerator() = default;

void FileEnumerator::Collect(const FilePath& directory) {
  if (!DirectoryExists(directory)) {
    return;
  }
  WIN32_FIND_DATAW data = {};
  const std::wstring query = directory.AppendASCII("*").value();
  HANDLE handle = ::FindFirstFileW(query.c_str(), &data);
  if (handle == INVALID_HANDLE_VALUE) {
    return;
  }
  std::vector<FilePath> subdirs;
  do {
    const std::wstring name = data.cFileName;
    if (name == L"." || name == L"..") {
      continue;
    }
    const bool is_dir = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (is_dir) {
      if (recursive_) {
        subdirs.push_back(directory.Append(name));
      }
      if ((file_type_ & DIRECTORIES) == 0) {
        continue;
      }
    } else if ((file_type_ & FILES) == 0) {
      continue;
    }
    if (!pattern_.empty() && !WildcardMatch(pattern_, name)) {
      continue;
    }
    entries_.push_back(directory.Append(name));
    is_directory_.push_back(is_dir);
  } while (::FindNextFileW(handle, &data));
  ::FindClose(handle);

  if (recursive_) {
    for (const FilePath& sub : subdirs) {
      Collect(sub);
    }
  }
}

FilePath FileEnumerator::Next() {
  if (index_ >= entries_.size()) {
    current_is_directory_ = false;
    return FilePath();
  }
  current_is_directory_ = is_directory_[index_];
  return entries_[index_++];
}

// ===========================================================================
// ScopedTempDir
// ===========================================================================

namespace {

std::wstring TempRoot() {
  wchar_t buffer[MAX_PATH + 1] = {};
  const DWORD length = ::GetTempPathW(MAX_PATH, buffer);
  if (length == 0) {
    return L".";
  }
  return std::wstring(buffer, length);
}

std::wstring RandomSuffix() {
  static std::atomic<uint32_t> counter{0};
  static std::mt19937 rng{std::random_device{}()};
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%08x%08x",
                static_cast<unsigned>(rng()),
                static_cast<unsigned>(counter.fetch_add(1)));
  return std::wstring(buffer, buffer + std::strlen(buffer));
}

bool RemoveTree(const std::wstring& path) {
  WIN32_FIND_DATAW data = {};
  HANDLE handle = ::FindFirstFileW((path + L"\\*").c_str(), &data);
  if (handle != INVALID_HANDLE_VALUE) {
    do {
      const std::wstring name = data.cFileName;
      if (name == L"." || name == L"..") {
        continue;
      }
      const std::wstring child = path + L"\\" + name;
      if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        RemoveTree(child);
      } else {
        ::SetFileAttributesW(child.c_str(), FILE_ATTRIBUTE_NORMAL);
        ::DeleteFileW(child.c_str());
      }
    } while (::FindNextFileW(handle, &data));
    ::FindClose(handle);
  }
  return ::RemoveDirectoryW(path.c_str()) != 0;
}

}  // namespace

ScopedTempDir::~ScopedTempDir() {
  if (!path_.empty()) {
    RemoveTree(path_.value());
    path_.clear();
  }
}

bool ScopedTempDir::CreateUniqueTempDir() {
  return CreateUniqueTempDirUnderPath(FilePath(TempRoot()));
}

bool ScopedTempDir::CreateUniqueTempDirUnderPath(const FilePath& base_path) {
  if (!path_.empty()) {
    return false;
  }
  if (!DirectoryExists(base_path)) {
    return false;
  }
  for (int attempt = 0; attempt < 100; ++attempt) {
    const FilePath candidate =
        base_path.Append(std::wstring(L"gc_test_") + RandomSuffix());
    if (::CreateDirectoryW(candidate.value().c_str(), nullptr)) {
      path_ = candidate;
      return true;
    }
  }
  return false;
}

FilePath ScopedTempDir::Take() {
  FilePath result = path_;
  path_.clear();
  return result;
}

// ===========================================================================
// PathService
// ===========================================================================

namespace {

std::wstring ExecutableDirectory() {
  wchar_t buffer[MAX_PATH + 1] = {};
  const DWORD length = ::GetModuleFileNameW(nullptr, buffer, MAX_PATH);
  if (length == 0) {
    return std::wstring();
  }
  std::wstring path(buffer, length);
  const size_t pos = path.find_last_of(L"\\/");
  return pos == std::wstring::npos ? std::wstring() : path.substr(0, pos);
}

}  // namespace

bool PathService::Get(int key, FilePath* result) {
  if (!result) {
    return false;
  }
  switch (key) {
    case DIR_CURRENT: {
      DWORD needed = ::GetCurrentDirectoryW(0, nullptr);
      if (needed == 0) {
        return false;
      }
      std::wstring buffer(needed, L'\0');
      const DWORD written = ::GetCurrentDirectoryW(needed, buffer.data());
      if (written == 0) {
        return false;
      }
      buffer.resize(written);
      *result = FilePath(buffer);
      return true;
    }
    case DIR_EXE: {
      const std::wstring dir = ExecutableDirectory();
      if (dir.empty()) {
        return false;
      }
      *result = FilePath(dir);
      return true;
    }
    case DIR_LOCAL_APP_DATA: {
      wchar_t buffer[MAX_PATH + 1] = {};
      const DWORD length = ::GetEnvironmentVariableW(L"LOCALAPPDATA", buffer,
                                                     MAX_PATH);
      if (length == 0 || length >= MAX_PATH) {
        return false;
      }
      *result = FilePath(std::wstring(buffer, length));
      return true;
    }
    case DIR_APP_DATA: {
      wchar_t buffer[MAX_PATH + 1] = {};
      const DWORD length =
          ::GetEnvironmentVariableW(L"APPDATA", buffer, MAX_PATH);
      if (length == 0 || length >= MAX_PATH) {
        return false;
      }
      *result = FilePath(std::wstring(buffer, length));
      return true;
    }
    default:
      return false;
  }
}

// ===========================================================================
// Uuid / RandInt
// ===========================================================================

namespace {

std::mt19937_64& Rng() {
  static thread_local std::mt19937_64 rng{std::random_device{}()};
  return rng;
}

}  // namespace

Uuid Uuid::GenerateRandomV4() {
  Uuid uuid;
  const uint64_t a = Rng()();
  const uint64_t b = Rng()();
  std::memcpy(uuid.bytes_, &a, 8);
  std::memcpy(uuid.bytes_ + 8, &b, 8);
  // 版本号 4、变体 10xx，与 RFC 4122 一致。
  uuid.bytes_[6] = static_cast<uint8_t>((uuid.bytes_[6] & 0x0F) | 0x40);
  uuid.bytes_[8] = static_cast<uint8_t>((uuid.bytes_[8] & 0x3F) | 0x80);
  return uuid;
}

std::string Uuid::AsLowercaseString() const {
  static const char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(36);
  for (int i = 0; i < 16; ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) {
      out.push_back('-');
    }
    out.push_back(kHex[bytes_[i] >> 4]);
    out.push_back(kHex[bytes_[i] & 0x0F]);
  }
  return out;
}

uint64_t RandUint64() {
  return Rng()();
}

int RandInt(int min, int max) {
  if (max <= min) {
    return min;
  }
  std::uniform_int_distribution<int> dist(min, max - 1);
  return dist(Rng());
}

// ===========================================================================
// 字符串工具
// ===========================================================================

namespace {

bool IsAsciiWhitespace(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' ||
         c == '\v';
}

char LowerAsciiChar(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

}  // namespace

std::string_view TrimWhitespaceASCII(std::string_view input,
                                     TrimPositions positions) {
  size_t begin = 0;
  size_t end = input.size();
  if (positions & TRIM_LEADING) {
    while (begin < end && IsAsciiWhitespace(input[begin])) {
      ++begin;
    }
  }
  if (positions & TRIM_TRAILING) {
    while (end > begin && IsAsciiWhitespace(input[end - 1])) {
      --end;
    }
  }
  return input.substr(begin, end - begin);
}

bool EqualsCaseInsensitiveASCII(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    if (LowerAsciiChar(a[i]) != LowerAsciiChar(b[i])) {
      return false;
    }
  }
  return true;
}

// ===========================================================================
// JSON 解析
// ===========================================================================

namespace {

class Parser {
 public:
  Parser(std::string_view text, int options) : text_(text), options_(options) {}

  std::optional<Value> Parse() {
    SkipWhitespace();
    auto value = ParseValue();
    if (!value) {
      return std::nullopt;
    }
    SkipWhitespace();
    if (pos_ != text_.size()) {
      return std::nullopt;  // 尾部有垃圾
    }
    return value;
  }

 private:
  void SkipWhitespace() {
    while (pos_ < text_.size()) {
      const char c = text_[pos_];
      if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
        ++pos_;
      } else {
        break;
      }
    }
  }

  bool AtEnd() const { return pos_ >= text_.size(); }
  char Peek() const { return pos_ < text_.size() ? text_[pos_] : '\0'; }

  bool Consume(char expected) {
    if (Peek() != expected) {
      return false;
    }
    ++pos_;
    return true;
  }

  std::optional<Value> ParseValue() {
    if (AtEnd()) {
      return std::nullopt;
    }
    switch (Peek()) {
      case '{':
        return ParseObject();
      case '[':
        return ParseArray();
      case '"': {
        std::string out;
        if (!ParseString(&out)) {
          return std::nullopt;
        }
        return Value(std::move(out));
      }
      case 't':
        if (text_.substr(pos_, 4) == "true") {
          pos_ += 4;
          return Value(true);
        }
        return std::nullopt;
      case 'f':
        if (text_.substr(pos_, 5) == "false") {
          pos_ += 5;
          return Value(false);
        }
        return std::nullopt;
      case 'n':
        if (text_.substr(pos_, 4) == "null") {
          pos_ += 4;
          return Value();
        }
        return std::nullopt;
      default:
        return ParseNumber();
    }
  }

  std::optional<Value> ParseObject() {
    if (!Consume('{')) {
      return std::nullopt;
    }
    Value::Dict dict;
    SkipWhitespace();
    if (Consume('}')) {
      return Value(std::move(dict));
    }
    while (true) {
      SkipWhitespace();
      std::string key;
      if (!ParseString(&key)) {
        return std::nullopt;
      }
      SkipWhitespace();
      if (!Consume(':')) {
        return std::nullopt;
      }
      SkipWhitespace();
      auto value = ParseValue();
      if (!value) {
        return std::nullopt;
      }
      dict.Set(key, std::move(*value));
      SkipWhitespace();
      if (Consume(',')) {
        SkipWhitespace();
        if ((options_ & JSON_ALLOW_TRAILING_COMMAS) && Peek() == '}') {
          ++pos_;
          return Value(std::move(dict));
        }
        continue;
      }
      if (Consume('}')) {
        return Value(std::move(dict));
      }
      return std::nullopt;
    }
  }

  std::optional<Value> ParseArray() {
    if (!Consume('[')) {
      return std::nullopt;
    }
    Value::List list;
    SkipWhitespace();
    if (Consume(']')) {
      return Value(std::move(list));
    }
    while (true) {
      SkipWhitespace();
      auto value = ParseValue();
      if (!value) {
        return std::nullopt;
      }
      list.Append(std::move(*value));
      SkipWhitespace();
      if (Consume(',')) {
        SkipWhitespace();
        if ((options_ & JSON_ALLOW_TRAILING_COMMAS) && Peek() == ']') {
          ++pos_;
          return Value(std::move(list));
        }
        continue;
      }
      if (Consume(']')) {
        return Value(std::move(list));
      }
      return std::nullopt;
    }
  }

  static void AppendUtf8(uint32_t code_point, std::string* out) {
    if (code_point < 0x80) {
      out->push_back(static_cast<char>(code_point));
    } else if (code_point < 0x800) {
      out->push_back(static_cast<char>(0xC0 | (code_point >> 6)));
      out->push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    } else if (code_point < 0x10000) {
      out->push_back(static_cast<char>(0xE0 | (code_point >> 12)));
      out->push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    } else {
      out->push_back(static_cast<char>(0xF0 | (code_point >> 18)));
      out->push_back(static_cast<char>(0x80 | ((code_point >> 12) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    }
  }

  bool ParseHex4(uint32_t* out) {
    if (pos_ + 4 > text_.size()) {
      return false;
    }
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = text_[pos_ + i];
      uint32_t digit = 0;
      if (c >= '0' && c <= '9') {
        digit = static_cast<uint32_t>(c - '0');
      } else if (c >= 'a' && c <= 'f') {
        digit = static_cast<uint32_t>(c - 'a' + 10);
      } else if (c >= 'A' && c <= 'F') {
        digit = static_cast<uint32_t>(c - 'A' + 10);
      } else {
        return false;
      }
      value = (value << 4) | digit;
    }
    pos_ += 4;
    *out = value;
    return true;
  }

  bool ParseString(std::string* out) {
    if (!Consume('"')) {
      return false;
    }
    std::string result;
    while (pos_ < text_.size()) {
      const char c = text_[pos_];
      if (c == '"') {
        ++pos_;
        out->swap(result);
        return true;
      }
      if (c == '\\') {
        ++pos_;
        if (AtEnd()) {
          return false;
        }
        const char esc = text_[pos_++];
        switch (esc) {
          case '"':
            result.push_back('"');
            break;
          case '\\':
            result.push_back('\\');
            break;
          case '/':
            result.push_back('/');
            break;
          case 'b':
            result.push_back('\b');
            break;
          case 'f':
            result.push_back('\f');
            break;
          case 'n':
            result.push_back('\n');
            break;
          case 'r':
            result.push_back('\r');
            break;
          case 't':
            result.push_back('\t');
            break;
          case 'u': {
            uint32_t code_point = 0;
            if (!ParseHex4(&code_point)) {
              return false;
            }
            // 代理对
            if (code_point >= 0xD800 && code_point <= 0xDBFF &&
                pos_ + 1 < text_.size() && text_[pos_] == '\\' &&
                text_[pos_ + 1] == 'u') {
              const size_t saved = pos_;
              pos_ += 2;
              uint32_t low = 0;
              if (ParseHex4(&low) && low >= 0xDC00 && low <= 0xDFFF) {
                code_point = 0x10000 + ((code_point - 0xD800) << 10) +
                             (low - 0xDC00);
              } else {
                pos_ = saved;
              }
            }
            AppendUtf8(code_point, &result);
            break;
          }
          default:
            return false;
        }
        continue;
      }
      if (static_cast<unsigned char>(c) < 0x20) {
        return false;  // 未转义的控制字符非法
      }
      result.push_back(c);
      ++pos_;
    }
    return false;  // 字符串没闭合
  }

  std::optional<Value> ParseNumber() {
    const size_t start = pos_;
    if (Peek() == '-') {
      ++pos_;
    }
    if (AtEnd()) {
      return std::nullopt;
    }
    if (Peek() == '0') {
      ++pos_;
    } else if (Peek() >= '1' && Peek() <= '9') {
      while (!AtEnd() && Peek() >= '0' && Peek() <= '9') {
        ++pos_;
      }
    } else {
      return std::nullopt;
    }
    bool is_double = false;
    if (!AtEnd() && Peek() == '.') {
      is_double = true;
      ++pos_;
      if (AtEnd() || Peek() < '0' || Peek() > '9') {
        return std::nullopt;
      }
      while (!AtEnd() && Peek() >= '0' && Peek() <= '9') {
        ++pos_;
      }
    }
    if (!AtEnd() && (Peek() == 'e' || Peek() == 'E')) {
      is_double = true;
      ++pos_;
      if (!AtEnd() && (Peek() == '+' || Peek() == '-')) {
        ++pos_;
      }
      if (AtEnd() || Peek() < '0' || Peek() > '9') {
        return std::nullopt;
      }
      while (!AtEnd() && Peek() >= '0' && Peek() <= '9') {
        ++pos_;
      }
    }
    const std::string_view token = text_.substr(start, pos_ - start);
    if (!is_double) {
      // 无小数点/指数：能塞进 int32 就当 INT（Chromium 的行为）。
      int int_value = 0;
      const auto result = std::from_chars(token.data(),
                                          token.data() + token.size(),
                                          int_value);
      if (result.ec == std::errc() &&
          result.ptr == token.data() + token.size()) {
        return Value(int_value);
      }
    }
    // 不用 std::from_chars<double>：libc++ 在部分版本里没有浮点重载
    // （只有整型），直接调会被解析到被 delete 的 bool 重载上。
    const std::string text(token);
    char* end = nullptr;
    const double double_value = std::strtod(text.c_str(), &end);
    if (end != text.c_str() + text.size()) {
      return std::nullopt;
    }
    return Value(double_value);
  }

  std::string_view text_;
  size_t pos_ = 0;
  int options_ = 0;
};

}  // namespace

std::optional<Value> JSONReader::Read(std::string_view json, int options) {
  Parser parser(json, options);
  return parser.Parse();
}

std::optional<Value::Dict> JSONReader::ReadDict(std::string_view json,
                                                int options) {
  auto value = Read(json, options);
  if (!value || !value->is_dict()) {
    return std::nullopt;
  }
  return std::move(value->GetDict());
}

std::optional<Value::List> JSONReader::ReadList(std::string_view json,
                                                int options) {
  auto value = Read(json, options);
  if (!value || !value->is_list()) {
    return std::nullopt;
  }
  return std::move(value->GetList());
}

// ===========================================================================
// JSON 序列化
// ===========================================================================

namespace {

void WriteEscapedString(std::string_view value, std::string* out) {
  out->push_back('"');
  for (const char c : value) {
    switch (c) {
      case '"':
        out->append("\\\"");
        break;
      case '\\':
        out->append("\\\\");
        break;
      case '\b':
        out->append("\\b");
        break;
      case '\f':
        out->append("\\f");
        break;
      case '\n':
        out->append("\\n");
        break;
      case '\r':
        out->append("\\r");
        break;
      case '\t':
        out->append("\\t");
        break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char buffer[8];
          std::snprintf(buffer, sizeof(buffer), "\\u%04x",
                        static_cast<unsigned>(static_cast<unsigned char>(c)));
          out->append(buffer);
        } else {
          out->push_back(c);
        }
        break;
    }
  }
  out->push_back('"');
}

void WriteNumber(double value, std::string* out) {
  if (!std::isfinite(value)) {
    out->append("null");
    return;
  }
  // 最短往返表示。注意 3.0 会写成 "3" —— 这是 Chromium 的真实行为
  // （NumberToString 用的是最短表示，不补 ".0"）。
  //
  // 不用 std::to_chars：libc++ 这个版本没有浮点重载。改成从 1 位精度往上
  // 试，第一个能原样读回来的就是最短表示——这是标准做法，结果与
  // to_chars 一致。
  char buffer[64];
  for (int precision = 1; precision <= 17; ++precision) {
    std::snprintf(buffer, sizeof(buffer), "%.*g", precision, value);
    if (std::strtod(buffer, nullptr) == value) {
      break;
    }
  }
  out->append(buffer);
}

// Chromium 的 pretty print 用 3 空格缩进。这个值只影响观感——core 的测试
// 只按子串检查，不比对整段文本，所以即便数字记错了也不会造成假失败。
constexpr int kIndentWidth = 3;

void WriteValue(const Value& value, int indent, int depth, std::string* out);

void WriteIndent(int indent, int depth, std::string* out) {
  if (indent == 0) {
    return;
  }
  out->push_back('\n');
  out->append(static_cast<size_t>(indent * depth), ' ');
}

void WriteDict(const Value::Dict& dict, int indent, int depth,
               std::string* out) {
  if (dict.empty()) {
    out->append("{}");
    return;
  }
  out->push_back('{');
  bool first = true;
  for (const auto& [key, child] : dict) {
    if (!first) {
      out->push_back(',');
    }
    first = false;
    WriteIndent(indent, depth + 1, out);
    WriteEscapedString(key, out);
    out->push_back(':');
    if (indent != 0) {
      out->push_back(' ');
    }
    WriteValue(child, indent, depth + 1, out);
  }
  WriteIndent(indent, depth, out);
  out->push_back('}');
}

void WriteList(const Value::List& list, int indent, int depth,
               std::string* out) {
  if (list.empty()) {
    out->append("[]");
    return;
  }
  out->push_back('[');
  bool first = true;
  for (const Value& child : list) {
    if (!first) {
      out->push_back(',');
    }
    first = false;
    WriteIndent(indent, depth + 1, out);
    WriteValue(child, indent, depth + 1, out);
  }
  WriteIndent(indent, depth, out);
  out->push_back(']');
}

void WriteValue(const Value& value, int indent, int depth, std::string* out) {
  switch (value.type()) {
    case Value::Type::NONE:
      out->append("null");
      break;
    case Value::Type::BOOL:
      out->append(value.GetBool() ? "true" : "false");
      break;
    case Value::Type::INT:
      out->append(std::to_string(value.GetInt()));
      break;
    case Value::Type::DOUBLE:
      WriteNumber(value.GetDouble(), out);
      break;
    case Value::Type::STRING:
      WriteEscapedString(value.GetString(), out);
      break;
    case Value::Type::DICT:
      WriteDict(value.GetDict(), indent, depth, out);
      break;
    case Value::Type::LIST:
      WriteList(value.GetList(), indent, depth, out);
      break;
  }
}

}  // namespace

bool JSONWriter::Write(const Value& node, std::string* json) {
  return WriteWithOptions(node, 0, json);
}

bool JSONWriter::WriteWithOptions(const Value& node,
                                  int options,
                                  std::string* json) {
  if (!json) {
    return false;
  }
  json->clear();
  const int indent = (options & OPTIONS_PRETTY_PRINT) ? kIndentWidth : 0;
  WriteValue(node, indent, 0, json);
  return true;
}

bool JSONWriter::Write(const Value::Dict& node, std::string* json) {
  return WriteWithOptions(node, 0, json);
}

bool JSONWriter::WriteWithOptions(const Value::Dict& node,
                                  int options,
                                  std::string* json) {
  return WriteWithOptions(Value(node.Clone()), options, json);
}

bool JSONWriter::Write(const Value::List& node, std::string* json) {
  return WriteWithOptions(node, 0, json);
}

bool JSONWriter::WriteWithOptions(const Value::List& node,
                                  int options,
                                  std::string* json) {
  return WriteWithOptions(Value(node.Clone()), options, json);
}

}  // namespace base

// ===========================================================================
// gtest 垫片的运行时
// ===========================================================================

namespace testing {

int g_failures = 0;
int g_assertion_failures = 0;
int g_tests_run = 0;

int AssertHelper::g_fatal_failures = 0;

std::vector<TestInfo>& Registry() {
  static std::vector<TestInfo> registry;
  return registry;
}

void ReportFailure(const char* file, int line, const std::string& message) {
  ++g_assertion_failures;
  std::fprintf(stderr, "  FAIL %s:%d: %s\n", file, line, message.c_str());
}

int RunAllTests() {
  for (const TestInfo& info : Registry()) {
    ++g_tests_run;
    const int before = g_assertion_failures;
    std::fprintf(stdout, "[ RUN      ] %s.%s\n", info.suite, info.name);
    std::fflush(stdout);
    info.body();
    if (g_assertion_failures != before) {
      ++g_failures;
      std::fprintf(stdout, "[  FAILED  ] %s.%s\n", info.suite, info.name);
    } else {
      std::fprintf(stdout, "[       OK ] %s.%s\n", info.suite, info.name);
    }
    std::fflush(stdout);
  }
  std::fprintf(stdout,
               "\n[==========] %d tests ran, %d failed, %d assertions failed\n",
               g_tests_run, g_failures, g_assertion_failures);
  return g_failures == 0 ? 0 : 1;
}

}  // namespace testing

// 单测可执行文件用这个 main。GUI 外壳（grancypher/host）不需要它，
// 编译时定义 GC_SHIM_NO_MAIN 把它排除掉，否则会和 WinMain 抢入口点。
#ifndef GC_SHIM_NO_MAIN
int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  return testing::RunAllTests();
}
#endif  // GC_SHIM_NO_MAIN
