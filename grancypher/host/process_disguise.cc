// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/process_disguise.h"

#include <windows.h>

#include <cwctype>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "grancypher/core/app_settings.h"
#include "grancypher/core/profile_manager.h"
#include "grancypher/host/host_log.h"

namespace grancypher {
namespace {

constexpr wchar_t kDisguiseName[] = L"chrome.exe";
// 同一目录里最常见的主程序名。硬链接枚举失败（非 NTFS / 权限不足）时用它
// 兜底把伪装切回原 exe。
constexpr const wchar_t* kOriginalCandidates[] = {L"grancypher_qt.exe",
                                                  L"Grancypher.exe"};

std::wstring ModulePath() {
  std::wstring buffer(MAX_PATH, L'\0');
  for (;;) {
    const DWORD length = ::GetModuleFileNameW(
        nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0) {
      return std::wstring();
    }
    if (length < buffer.size()) {
      buffer.resize(length);
      return buffer;
    }
    buffer.resize(buffer.size() * 2);
  }
}

std::wstring FileNameOf(const std::wstring& path) {
  const size_t slash = path.find_last_of(L"\\/");
  return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring DirectoryOf(const std::wstring& path) {
  const size_t slash = path.find_last_of(L"\\/");
  return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

std::wstring JoinPath(const std::wstring& directory,
                      const std::wstring& name) {
  if (directory.empty()) {
    return name;
  }
  const wchar_t last = directory.back();
  return last == L'\\' || last == L'/' ? directory + name
                                       : directory + L'\\' + name;
}

bool SameText(const std::wstring& left, const std::wstring& right) {
  return ::CompareStringOrdinal(left.c_str(), static_cast<int>(left.size()),
                                right.c_str(), static_cast<int>(right.size()),
                                TRUE) == CSTR_EQUAL;
}

bool FileExists(const std::wstring& path) {
  const DWORD attributes = ::GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

// 两个路径是否指向同一个文件。硬链接共用文件标识，因此这条判断也用来
// 确认 chrome.exe 链接没有落后于当前 exe。
bool SameFile(const std::wstring& left, const std::wstring& right) {
  const auto identity = [](const std::wstring& path,
                           BY_HANDLE_FILE_INFORMATION* info) {
    HANDLE handle = ::CreateFileW(
        path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
      return false;
    }
    const BOOL ok = ::GetFileInformationByHandle(handle, info);
    ::CloseHandle(handle);
    return ok != FALSE;
  };

  BY_HANDLE_FILE_INFORMATION left_info{};
  BY_HANDLE_FILE_INFORMATION right_info{};
  if (!identity(left, &left_info) || !identity(right, &right_info)) {
    return false;
  }
  return left_info.dwVolumeSerialNumber == right_info.dwVolumeSerialNumber &&
         left_info.nFileIndexHigh == right_info.nFileIndexHigh &&
         left_info.nFileIndexLow == right_info.nFileIndexLow;
}

// FindFirstFileNameW 返回 \??\C:\... 形式的名字，去掉设备前缀。
std::wstring StripDevicePrefix(const std::wstring& name) {
  // \??\C:\... 和 \\?\C:\... 前缀都是 4 个字符。
  if (name.rfind(L"\\??\\", 0) == 0 || name.rfind(L"\\\\?\\", 0) == 0) {
    return name.substr(4);
  }
  return name;
}

// 枚举一个文件的所有硬链接名。只支持 NTFS；失败时返回空。
std::vector<std::wstring> HardLinkNames(const std::wstring& path) {
  std::vector<std::wstring> names;
  std::wstring buffer(1024, L'\0');
  DWORD length = static_cast<DWORD>(buffer.size());
  HANDLE find = ::FindFirstFileNameW(path.c_str(), 0, &length, buffer.data());
  if (find == INVALID_HANDLE_VALUE) {
    return names;
  }
  for (;;) {
    // Win32 reports a length that includes the terminating NUL. Keeping it
    // would hide chrome.exe from the name comparison and truncate the relaunch
    // command line before its profile and restart arguments.
    names.emplace_back(buffer.data());
    length = static_cast<DWORD>(buffer.size());
    if (!::FindNextFileNameW(find, &length, buffer.data())) {
      break;
    }
  }
  ::FindClose(find);
  return names;
}

// 伪装状态下找到 chrome.exe 背后的原始 exe（一定在同一目录）。
std::wstring FindOriginalExecutable(const std::wstring& disguised) {
  const std::wstring directory = DirectoryOf(disguised);
  for (const std::wstring& link : HardLinkNames(disguised)) {
    const std::wstring name = FileNameOf(StripDevicePrefix(link));
    if (name.empty() || SameText(name, kDisguiseName)) {
      continue;
    }
    const std::wstring candidate = JoinPath(directory, name);
    if (SameFile(candidate, disguised)) {
      return candidate;
    }
  }
  // 非 NTFS（复制出来的 chrome.exe）或枚举失败时按常见程序名找。
  for (const wchar_t* candidate_name : kOriginalCandidates) {
    const std::wstring candidate = JoinPath(directory, candidate_name);
    if (FileExists(candidate) && !SameText(candidate, disguised)) {
      return candidate;
    }
  }
  return std::wstring();
}

// 返回 chrome.exe 的完整路径；失败返回空并写 |error|。
std::wstring EnsureDisguiseLink(const std::wstring& original,
                                std::string* error) {
  const std::wstring target = JoinPath(DirectoryOf(original), kDisguiseName);
  if (SameFile(original, target)) {
    return target;
  }
  // 旧版本留下的链接 / 副本（或用户手工放的文件）：先清掉再重建。
  if (FileExists(target) && !::DeleteFileW(target.c_str())) {
    if (error != nullptr) {
      *error = "无法替换已有的 chrome.exe（错误码 " +
               std::to_string(::GetLastError()) + "）";
    }
    return std::wstring();
  }
  if (::CreateHardLinkW(target.c_str(), original.c_str(), nullptr)) {
    return target;
  }
  // 非 NTFS 卷不支持硬链接：退回复制一份。每次从原 exe 启动都会重新核对
  // 并覆盖，所以不会长期停留在旧版本。
  if (::CopyFileW(original.c_str(), target.c_str(), FALSE)) {
    return target;
  }
  if (error != nullptr) {
    *error = "无法创建 chrome.exe（错误码 " +
             std::to_string(::GetLastError()) + "）";
  }
  return std::wstring();
}

// Windows 命令行里 argv[0] 的结束位置（引号按 CommandLineToArgvW 规则）。
size_t ProgramTokenEnd(const std::wstring& command_line) {
  size_t index = 0;
  while (index < command_line.size() && std::iswspace(command_line[index])) {
    ++index;
  }
  if (index >= command_line.size()) {
    return command_line.size();
  }
  if (command_line[index] == L'"') {
    ++index;
    size_t backslashes = 0;
    while (index < command_line.size()) {
      const wchar_t ch = command_line[index];
      if (ch == L'\\') {
        ++backslashes;
        ++index;
        continue;
      }
      if (ch == L'"' && backslashes % 2 == 0) {
        return index + 1;
      }
      backslashes = 0;
      ++index;
    }
    return command_line.size();
  }
  while (index < command_line.size() && !std::iswspace(command_line[index])) {
    ++index;
  }
  return index;
}

std::wstring QuoteArgument(const std::wstring& argument) {
  if (!argument.empty() &&
      argument.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
    return argument;
  }
  std::wstring quoted = L"\"";
  for (auto it = argument.begin();; ++it) {
    size_t backslashes = 0;
    while (it != argument.end() && *it == L'\\') {
      ++it;
      ++backslashes;
    }
    if (it == argument.end()) {
      quoted.append(backslashes * 2, L'\\');
      break;
    }
    if (*it == L'"') {
      quoted.append(backslashes * 2 + 1, L'\\');
      quoted.push_back(L'"');
    } else {
      quoted.append(backslashes, L'\\');
      quoted.push_back(*it);
    }
  }
  quoted.push_back(L'"');
  return quoted;
}

// 用 |executable| 重新拉起自己，参数原样保留（只替换 argv[0]）。
bool SpawnDetached(const std::wstring& executable,
                   const std::string& narrow_error_prefix,
                   std::string* error) {
  const std::wstring command_line_raw = ::GetCommandLineW();
  const size_t token_end = ProgramTokenEnd(command_line_raw);
  std::wstring command_line =
      QuoteArgument(executable) + command_line_raw.substr(token_end);

  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  const BOOL ok =
      ::CreateProcessW(executable.c_str(), command_line.data(), nullptr,
                       nullptr, FALSE, 0, nullptr, nullptr, &startup, &process);
  if (process.hThread != nullptr) {
    ::CloseHandle(process.hThread);
  }
  if (process.hProcess != nullptr) {
    ::CloseHandle(process.hProcess);
  }
  if (!ok) {
    if (error != nullptr) {
      *error = narrow_error_prefix + "（错误码 " +
               std::to_string(::GetLastError()) + "）";
    }
    return false;
  }
  return true;
}

}  // namespace

bool ApplyProcessDisguiseAtStartup(const std::vector<std::string>& arguments,
                                   std::string* error) {
  if (error != nullptr) {
    error->clear();
  }
  const std::wstring current = ModulePath();
  if (current.empty()) {
    if (error != nullptr) {
      *error = "无法取得当前程序路径";
    }
    return false;
  }
  const bool disguised = SameText(FileNameOf(current), kDisguiseName);

  // 设置按「本次启动会用的配置」读——和 qt_main.cc 的解析顺序保持一致。
  ProfileManager profiles(ProfileManager::DefaultDataDirectory(),
                          ProfileManager::DefaultProgramDirectory());
  std::string profile_error;
  std::string profile_name =
      profiles.ResolveStartupProfile(arguments, &profile_error);
  if (profile_name.empty()) {
    profile_name = ProfileManager::kDefaultProfile;
  }
  const base::FilePath settings_path =
      profiles.ProfileDirectory(profile_name).AppendASCII("settings.json");
  // 文件还不存在（首次运行 / 旧版配置尚未迁移）时保持现状。伪装是显式
  // 开启的选项，不存在「默认要改」的情形。
  if (!base::PathExists(settings_path)) {
    return false;
  }
  std::string load_error;
  auto loaded = LoadSettings(settings_path, &load_error);
  if (!loaded.has_value()) {
    if (error != nullptr) {
      *error = "读取设置失败: " + load_error;
    }
    return false;
  }

  if (loaded->disguise_process_name && !disguised) {
    const std::wstring target = EnsureDisguiseLink(current, error);
    if (target.empty()) {
      return false;
    }
    if (!SpawnDetached(target, "无法以 chrome.exe 重新启动", error)) {
      return false;
    }
    LogApp("进程名伪装：已用 " + Narrow(FileNameOf(target)) +
           " 重新拉起，原进程退出");
    return true;
  }

  if (!loaded->disguise_process_name && disguised) {
    const std::wstring original = FindOriginalExecutable(current);
    if (original.empty()) {
      if (error != nullptr) {
        *error = "找不到原始可执行文件，保持 chrome.exe 名称";
      }
      return false;
    }
    if (!SpawnDetached(original, "无法恢复原始程序名", error)) {
      return false;
    }
    LogApp("进程名伪装：已恢复为 " + Narrow(FileNameOf(original)) +
           "，原进程退出");
    return true;
  }

  return false;
}

std::wstring OriginalExecutableFileName() {
  const std::wstring current = ModulePath();
  if (current.empty()) {
    return std::wstring();
  }
  if (!SameText(FileNameOf(current), kDisguiseName)) {
    return FileNameOf(current);
  }
  const std::wstring original = FindOriginalExecutable(current);
  return original.empty() ? std::wstring() : FileNameOf(original);
}

}  // namespace grancypher
