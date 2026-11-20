// Copyright 2026 Grancypher. All rights reserved.

#include "profile_manager.h"

#include <algorithm>
#include <iterator>
#include <string_view>
#include <utility>

#include "base/base_paths.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/i18n/char_iterator.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/path_service.h"
#include "base/rand_util.h"
#include "base/strings/string_util.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "unicode/uchar.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace grancypher {
namespace {

// LocalizationCatalog.cs:552「默认配置」的四种译名。用户可能用
// --profile "Default profile" 启动，必须能认出来。
constexpr const char* kDefaultProfileLabels[] = {"默认配置", "預設設定檔",
                                                 "Default profile",
                                                 "既定のプロファイル"};

// Windows 保留设备名（IsValidName 拒绝）。
constexpr const char* kReservedNames[] = {
    "CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4",
    "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3",
    "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};

constexpr std::string_view kLocationSuffix = ".location.json";
constexpr auto kProfileOrderFile = FILE_PATH_LITERAL("profile-order.json");

void SetError(std::string* error, std::string message) {
  if (error) {
    *error = std::move(message);
  }
}

std::string TrimAscii(const std::string& input) {
  return std::string(base::TrimWhitespaceASCII(input, base::TRIM_ALL));
}

// C# StringComparer.OrdinalIgnoreCase 的 ASCII 近似。非 ASCII 字节按原样比较
// （UTF-8 里同一汉字编码唯一，所以对中文名等价）。
char LowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool EqualsIgnoreCase(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    if (LowerAscii(a[i]) != LowerAscii(b[i])) {
      return false;
    }
  }
  return true;
}

bool CaseInsensitiveLess(const std::string& a, const std::string& b) {
  const size_t shorter = std::min(a.size(), b.size());
  for (size_t i = 0; i < shorter; ++i) {
    const char la = LowerAscii(a[i]);
    const char lb = LowerAscii(b[i]);
    if (la != lb) {
      return la < lb;
    }
  }
  return a.size() < b.size();
}

base::FilePath ToPath(const std::string& utf8) {
  return base::FilePath::FromUTF8Unsafe(utf8);
}

std::string ToUtf8(const base::FilePath& path) {
  return path.AsUTF8Unsafe();
}

// 旧版一律先 Path.GetFullPath 再比较。GetFullPath 不做符号链接解析、
// 也不要求路径存在，这里对齐：相对路径按当前工作目录展开。
base::FilePath MakeAbsolute(const base::FilePath& path) {
  if (path.IsAbsolute()) {
    return path;
  }
  base::FilePath current;
  if (base::PathService::Get(base::DIR_CURRENT, &current)) {
    return current.Append(path);
  }
  return path;
}

// 对应旧版 ProfileService.ContainsPath：parent 等于 child，或 child 在 parent 之下。
bool ContainsPath(const base::FilePath& parent_in,
                  const base::FilePath& child_in) {
  const std::string parent =
      ToUtf8(MakeAbsolute(parent_in).StripTrailingSeparators());
  const std::string child =
      ToUtf8(MakeAbsolute(child_in).StripTrailingSeparators());
  if (EqualsIgnoreCase(parent, child)) {
    return true;
  }
  // 分隔符在 UTF-8 串里可能是 '\'（Windows）或 '/'（POSIX），两种都认。
  return child.size() > parent.size() &&
         child.compare(0, parent.size(), parent) == 0 &&
         (child[parent.size()] == '\\' || child[parent.size()] == '/');
}

// Guid.NewGuid().ToString("N")：32 个十六进制字符，无连字符。
std::string RandomId() {
  std::string id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  id.erase(std::remove(id.begin(), id.end(), '-'), id.end());
  return id;
}

// "Account_" + 32 位十六进制。旧版用它判断「这是自动生成的固定标识」。
bool IsGeneratedIdentity(const std::string& identity) {
  constexpr std::string_view kPrefix = "Account_";
  if (identity.size() != kPrefix.size() + 32) {
    return false;
  }
  if (!EqualsIgnoreCase(std::string_view(identity).substr(0, kPrefix.size()),
                        kPrefix)) {
    return false;
  }
  for (size_t i = kPrefix.size(); i < identity.size(); ++i) {
    const char c = LowerAscii(identity[i]);
    const bool is_hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    if (!is_hex) {
      return false;
    }
  }
  return true;
}

// E5 目录迁移：正在复制的目标目录里留的标记。看到它说明上次复制到一半
// （进程被杀/断电），下次启动可以继续收尾，而不是要求用户重新选目录。
constexpr char kRelocationMarker[] = ".grancypher-relocation-in-progress";

const char* const kAppLanguageNames[] = {"SimplifiedChinese",
                                        "TraditionalChinese", "English",
                                        "Japanese"};

bool IsUncPath(const base::FilePath& path) {
  const std::string utf8 = ToUtf8(path);
  return utf8.size() >= 2 && utf8[0] == '\\' && utf8[1] == '\\';
}

// 链接 / 目录联接（junction）。跨盘搬移、递归删除之前必须逐级检查：
// 链接会让「复制」把链接目标的内容也拽进来，让「删除」删到目录外面去。
bool IsLinkedDirectory(const base::FilePath& path) {
#if BUILDFLAG(IS_WIN)
  const DWORD attributes = ::GetFileAttributesW(path.value().c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
  struct stat info = {};
  if (lstat(path.value().c_str(), &info) != 0) {
    return false;
  }
  return S_ISLNK(info.st_mode);
#endif
}

bool EnsureNoLinkedAncestor(const base::FilePath& path,
                            const std::string& message,
                            std::string* error) {
  base::FilePath current = MakeAbsolute(path);
  while (!current.empty()) {
    if (base::PathExists(current) && IsLinkedDirectory(current)) {
      SetError(error, message);
      return false;
    }
    const base::FilePath parent = current.DirName();
    if (parent == current) {
      break;
    }
    current = parent;
  }
  return true;
}

bool DirectoryIsEmpty(const base::FilePath& path) {
  if (!base::DirectoryExists(path)) {
    return true;
  }
  base::FileEnumerator entries(path, /*recursive=*/false,
                               base::FileEnumerator::FILES |
                                   base::FileEnumerator::DIRECTORIES);
  return entries.Next().empty();
}

// 盘符 / 挂载点根。旧版用 Path.GetPathRoot；这里沿 DirName 走到不动点。
base::FilePath PathRootOf(const base::FilePath& path) {
  base::FilePath current = MakeAbsolute(path);
  while (true) {
    const base::FilePath parent = current.DirName();
    if (parent == current || parent.empty()) {
      return current;
    }
    current = parent;
  }
}

base::FilePath WindowsDirectory() {
#if BUILDFLAG(IS_WIN)
  wchar_t buffer[MAX_PATH];
  const UINT length = ::GetWindowsDirectoryW(buffer, MAX_PATH);
  if (length > 0 && length < MAX_PATH) {
    return base::FilePath(base::FilePath::StringType(buffer, length));
  }
#endif
  return base::FilePath();
}

// 递归检查目录树里有没有链接。
bool ContainsLinkedEntry(const base::FilePath& root,
                         const std::string& message,
                         std::string* error) {
  if (!base::DirectoryExists(root)) {
    return false;
  }
  base::FileEnumerator entries(root, /*recursive=*/true,
                               base::FileEnumerator::FILES |
                                   base::FileEnumerator::DIRECTORIES);
  for (base::FilePath path = entries.Next(); !path.empty();
       path = entries.Next()) {
    if (IsLinkedDirectory(path)) {
      SetError(error, message);
      return true;
    }
  }
  return false;
}

// 对应旧版 CopyDirectory：先整树检查链接，再建目录、逐个文件复制。
// |overwrite| 为 false 时保留目标里已有的同名文件（缓存搬移用，
// 旧版也是 overwrite:false）。
bool CopyDirectoryRecursive(const base::FilePath& source,
                            const base::FilePath& target,
                            std::string* error,
                            bool overwrite = true) {
  if (!EnsureNoLinkedAncestor(source, "配置文件夹含有链接，无法自动迁移。",
                              error) ||
      !EnsureNoLinkedAncestor(target, "目标目录含有链接，无法安全复制。",
                              error)) {
    return false;
  }
  if (!base::DirectoryExists(source)) {
    SetError(error, "源配置目录不存在：" + ToUtf8(source));
    return false;
  }
  if (ContainsLinkedEntry(source, "配置文件夹含有链接，无法自动迁移。",
                          error) ||
      ContainsLinkedEntry(target, "目标目录含有链接，无法安全复制。", error)) {
    return false;
  }
  if (!base::CreateDirectory(target)) {
    SetError(error, "无法创建目标配置目录：" + ToUtf8(target));
    return false;
  }
  base::FileEnumerator entries(source, /*recursive=*/true,
                               base::FileEnumerator::FILES |
                                   base::FileEnumerator::DIRECTORIES);
  for (base::FilePath path = entries.Next(); !path.empty();
       path = entries.Next()) {
    base::FilePath relative;
    if (!source.AppendRelativePath(path, &relative)) {
      SetError(error, "无法计算迁移相对路径：" + ToUtf8(path));
      return false;
    }
    const base::FilePath destination = target.Append(relative);
    if (base::DirectoryExists(path)) {
      if (!base::CreateDirectory(destination)) {
        SetError(error, "无法创建目标子目录：" + ToUtf8(destination));
        return false;
      }
      continue;
    }
    if (!overwrite && base::PathExists(destination)) {
      continue;
    }
    if (!base::CreateDirectory(destination.DirName()) ||
        !base::CopyFile(path, destination)) {
      SetError(error, "无法复制文件：" + ToUtf8(path));
      return false;
    }
  }
  return true;
}

bool ReadJsonDict(const base::FilePath& path, base::Value::Dict* out);

// 对应旧版 ValidateExistingConfiguration：会接管一份已有配置之前，先确认
// 它是旧版能读的那种文件，而不是随便一个 settings.json。
bool ValidateExistingConfiguration(const base::FilePath& folder,
                                   std::string* error) {
  base::Value::Dict settings;
  if (!ReadJsonDict(folder.Append(FILE_PATH_LITERAL("settings.json")),
                    &settings)) {
    SetError(error, "所选目录的用户配置文件无效。");
    return false;
  }
  std::string detail;
  if (!ValidateSettingsDocument(settings, &detail)) {
    SetError(error, "所选目录的用户配置文件无效。" + detail);
    return false;
  }
  return true;
}

bool ReadJsonDict(const base::FilePath& path, base::Value::Dict* out) {
  std::string contents;
  if (!base::ReadFileToString(path, &contents)) {
    return false;
  }
  auto parsed = base::JSONReader::ReadDict(contents, base::JSON_PARSE_RFC);
  if (!parsed) {
    return false;
  }
  *out = std::move(*parsed);
  return true;
}

bool DictToJson(const base::Value::Dict& dict, std::string* json) {
  return base::JSONWriter::WriteWithOptions(
      dict, base::JSONWriter::OPTIONS_PRETTY_PRINT, json);
}

// 先写临时文件再改名。旧版所有配置写入都是这个模式，防止断电留下半个文件。
bool WriteFileAtomically(const base::FilePath& path,
                         const std::string& contents) {
  const base::FilePath temp =
      path.DirName().Append(ToPath(ToUtf8(path.BaseName()) + "." + RandomId() +
                                   ".tmp"));
  if (!base::WriteFile(temp, contents)) {
    return false;
  }
  if (!base::Move(temp, path)) {
    base::DeleteFile(temp);
    return false;
  }
  return true;
}

bool WriteJsonAtomically(const base::FilePath& path,
                         const base::Value::Dict& dict) {
  std::string json;
  if (!DictToJson(dict, &json)) {
    return false;
  }
  return WriteFileAtomically(path, json);
}

// Windows 的 LockFile 只有独占语义，没有共享锁。为了模拟旧版的
// FileShare.ReadWrite / FileShare.None：
//   共享租约 → 锁「一个随机字节」，不同租约互不重叠；
//   独占租约 → 锁 [0, 2GB)，与任何共享租约必然重叠。
// 随机偏移有极小概率撞车（撞上就重试几次），比按 PID 分配安全：
// 同进程内也能拿到多个共享租约。
// POSIX 直接用 fcntl 的 F_RDLCK / F_WRLCK，语义天然吻合。
#if BUILDFLAG(IS_WIN)
constexpr DWORD kExclusiveLockLength = 0x7FFFFFFF;
constexpr uint32_t kSharedLockOffsetMin = 1;
constexpr uint32_t kSharedLockOffsetMax = 60000;
constexpr int kSharedLockAttempts = 8;
#endif

std::optional<base::File> TryLockFile(const base::FilePath& path,
                                      bool exclusive,
                                      uint32_t* lock_offset,
                                      std::string* error) {
  base::File file(path, base::File::FLAG_OPEN_ALWAYS | base::File::FLAG_READ |
                            base::File::FLAG_WRITE);
  if (!file.IsValid()) {
    SetError(error, "无法打开配置锁文件：" + ToUtf8(path));
    return std::nullopt;
  }
#if BUILDFLAG(IS_WIN)
  // 注意用的是 LockFileEx 而不是 LockFile：
  //   * LockFile 只有 5 个参数、不支持 OVERLAPPED、而且**会阻塞**直到拿到锁。
  //     用它的话，"配置正在被其他实例占用"这条分支永远不会走到——第二个
  //     实例会直接挂死在启动阶段。
  //   * LockFileEx + LOCKFILE_FAIL_IMMEDIATELY 才是"立刻试一次，失败就返回"，
  //     与旧版 FileShare.None 的语义吻合。
  OVERLAPPED overlapped = {};
  if (exclusive) {
    if (!::LockFileEx(file.GetPlatformFile(),
                      LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
                      /*dwReserved=*/0, kExclusiveLockLength,
                      /*high=*/0, &overlapped)) {
      SetError(error, "配置正在被其他实例占用。");
      return std::nullopt;
    }
    *lock_offset = 0;
    return file;
  }
  for (int attempt = 0; attempt < kSharedLockAttempts; ++attempt) {
    const uint32_t offset = base::RandInt(kSharedLockOffsetMin,
                                          kSharedLockOffsetMax);
    OVERLAPPED shared = {};
    shared.Offset = offset;
    if (::LockFileEx(file.GetPlatformFile(), LOCKFILE_FAIL_IMMEDIATELY,
                     /*dwReserved=*/0, /*low=*/1, /*high=*/0, &shared)) {
      *lock_offset = offset;
      return file;
    }
  }
  SetError(error, "配置正在被其他实例占用。");
  return std::nullopt;
#else
  struct flock lock = {};
  lock.l_type = exclusive ? F_WRLCK : F_RDLCK;
  lock.l_whence = SEEK_SET;
  lock.l_start = 0;
  lock.l_len = 0;
  if (fcntl(file.GetPlatformFile(), F_SETLK, &lock) != 0) {
    SetError(error, "配置正在被其他实例占用。");
    return std::nullopt;
  }
  *lock_offset = 0;
  return file;
#endif
}

}  // namespace

// ---------------------------------------------------------------------------
// ProfileLease
// ---------------------------------------------------------------------------

ProfileLease::ProfileLease(base::File file,
                           bool exclusive,
                           uint32_t lock_offset)
    : file_(std::move(file)),
      exclusive_(exclusive),
      lock_offset_(lock_offset) {}

ProfileLease::~ProfileLease() {
  if (!file_.IsValid()) {
    return;
  }
  // 关闭文件句柄本身就会释放锁，这里显式解锁只是让时序可预测。
  //
  // UnlockFileEx 的区间起点来自 OVERLAPPED 的 Offset/OffsetHigh，所以共享
  // 租约必须把当初锁的那个随机字节填回去——用默认的 0 会解错区间，锁会
  // 一直留到句柄关闭。
#if BUILDFLAG(IS_WIN)
  OVERLAPPED overlapped = {};
  if (exclusive_) {
    ::UnlockFileEx(file_.GetPlatformFile(), /*dwReserved=*/0,
                   kExclusiveLockLength, /*high=*/0, &overlapped);
  } else {
    overlapped.Offset = lock_offset_;
    ::UnlockFileEx(file_.GetPlatformFile(), /*dwReserved=*/0, /*low=*/1,
                   /*high=*/0, &overlapped);
  }
#else
  struct flock lock = {};
  lock.l_type = F_UNLCK;
  lock.l_whence = SEEK_SET;
  lock.l_start = 0;
  lock.l_len = 0;
  fcntl(file_.GetPlatformFile(), F_SETLK, &lock);
#endif
}

// ---------------------------------------------------------------------------
// ProfileManager：构造与路径
// ---------------------------------------------------------------------------

ProfileManager::ProfileManager(base::FilePath data_directory,
                               base::FilePath program_directory)
    : data_directory_(std::move(data_directory)),
      program_directory_(std::move(program_directory)) {}

ProfileManager::~ProfileManager() = default;

// static
base::FilePath ProfileManager::DefaultDataDirectory() {
  base::FilePath root;
  // Windows: %LOCALAPPDATA%；macOS: ~/Library/Application Support；
  // Linux: ~/.config。目录名保持 Grancypher 不变，迁移逻辑才认得出旧数据。
  if (!base::PathService::Get(base::DIR_LOCAL_APP_DATA, &root)) {
    return base::FilePath();
  }
  return root.Append(FILE_PATH_LITERAL("Grancypher"));
}

// static
base::FilePath ProfileManager::DefaultProgramDirectory() {
  base::FilePath exe;
  if (!base::PathService::Get(base::DIR_EXE, &exe)) {
    return base::FilePath();
  }
  return exe;
}

base::FilePath ProfileManager::ProfileRoot() const {
  return data_directory_.Append(FILE_PATH_LITERAL("Profiles"));
}

base::FilePath ProfileManager::LocationPath(const std::string& name) const {
  return ProfileRoot().Append(ToPath(name + std::string(kLocationSuffix)));
}

// ---------------------------------------------------------------------------
// 名称校验
// ---------------------------------------------------------------------------

// static
bool ProfileManager::IsValidName(const std::string& name) {
  if (name.empty()) {
    return false;
  }
  size_t count = 0;
  for (base::i18n::UTF8CharIterator it(name); !it.end(); it.Advance()) {
    const UChar32 code_point = it.get();
    // 旧版是 char.IsLetterOrDigit —— 汉字、假名、拉丁字母都算。
    if (!(u_isalnum(code_point) || code_point == '-' || code_point == '_')) {
      return false;
    }
    if (++count > kMaxNameLength) {
      return false;
    }
  }
  if (count == 0) {
    return false;
  }
  for (const char* reserved : kReservedNames) {
    if (EqualsIgnoreCase(name, reserved)) {
      return false;
    }
  }
  return true;
}

// static
bool ProfileManager::IsValidDisplayName(const std::string& display_name,
                                        std::string* normalized) {
  const std::string trimmed = TrimAscii(display_name);
  size_t count = 0;
  for (base::i18n::UTF8CharIterator it(trimmed); !it.end(); it.Advance()) {
    if (u_iscntrl(it.get())) {
      return false;
    }
    if (++count > kMaxNameLength) {
      return false;
    }
  }
  if (count == 0) {
    return false;
  }
  if (normalized) {
    *normalized = trimmed;
  }
  return true;
}

std::string ProfileManager::ResolveName(const std::string& name,
                                        std::string* error) const {
  if (!IsValidName(name)) {
    SetError(error,
             "账户名称须为 1–48 个字母、数字、汉字、短横线或下划线，"
             "不能使用系统保留名称。");
    return std::string();
  }
  for (const std::string& existing : List()) {
    if (EqualsIgnoreCase(existing, name)) {
      return existing;
    }
  }
  return name;
}

// ---------------------------------------------------------------------------
// 枚举
// ---------------------------------------------------------------------------

std::vector<std::string> ProfileManager::List() const {
  std::vector<std::string> names{kDefaultProfile};

  auto add = [&names](const std::string& candidate) {
    if (!IsValidName(candidate)) {
      return;
    }
    for (const std::string& existing : names) {
      if (EqualsIgnoreCase(existing, candidate)) {
        return;
      }
    }
    names.push_back(candidate);
  };

  // 来源 1：0.4 之前的旧布局，配置直接躺在安装目录里。
  if (!program_directory_.empty() && base::DirectoryExists(program_directory_)) {
    base::FileEnumerator files(program_directory_, /*recursive=*/false,
                               base::FileEnumerator::FILES,
                               FILE_PATH_LITERAL("settings.*.json"));
    for (base::FilePath path = files.Next(); !path.empty();
         path = files.Next()) {
      const std::string file_name = ToUtf8(path.BaseName());
      // "settings." (9) + <name> + ".json" (5)
      if (file_name.size() <= 14) {
        continue;
      }
      add(file_name.substr(9, file_name.size() - 14));
    }
  }

  // 来源 2、3：Profiles 目录下的位置注册表与普通子目录。
  const base::FilePath profile_root = ProfileRoot();
  if (!base::DirectoryExists(profile_root)) {
    return names;
  }

  std::vector<std::string> mapped_directories;
  {
    base::FileEnumerator locations(profile_root, /*recursive=*/false,
                                   base::FileEnumerator::FILES,
                                   FILE_PATH_LITERAL("*.location.json"));
    for (base::FilePath path = locations.Next(); !path.empty();
         path = locations.Next()) {
      const std::string file_name = ToUtf8(path.BaseName());
      if (file_name.size() <= kLocationSuffix.size()) {
        continue;
      }
      const std::string identity =
          file_name.substr(0, file_name.size() - kLocationSuffix.size());
      if (!IsValidName(identity)) {
        continue;
      }
      const ProfileLocation location = ReadLocation(identity);
      base::FilePath directory;
      if (location.directory && !location.directory->empty()) {
        directory = MakeAbsolute(ToPath(*location.directory));
        // 被搬走的目录归它的稳定标识所有，不能再按目录名当成另一个配置。
        mapped_directories.push_back(ToUtf8(directory));
      } else {
        directory = profile_root.Append(ToPath(identity));
      }
      if (base::PathExists(directory.Append(FILE_PATH_LITERAL("settings.json")))) {
        add(identity);
      }
    }
  }

  {
    base::FileEnumerator directories(profile_root, /*recursive=*/false,
                                     base::FileEnumerator::DIRECTORIES);
    for (base::FilePath path = directories.Next(); !path.empty();
         path = directories.Next()) {
      const std::string full = ToUtf8(MakeAbsolute(path));
      bool is_mapped = false;
      for (const std::string& mapped : mapped_directories) {
        if (EqualsIgnoreCase(mapped, full)) {
          is_mapped = true;
          break;
        }
      }
      if (is_mapped) {
        continue;
      }
      if (!base::PathExists(path.Append(FILE_PATH_LITERAL("settings.json")))) {
        continue;
      }
      add(ToUtf8(path.BaseName()));
    }
  }

  // Default 固定第一，其余大小写不敏感排序。
  std::stable_sort(names.begin() + 1, names.end(), CaseInsensitiveLess);
  return names;
}

std::vector<std::string> ProfileManager::ListInDisplayOrder() const {
  auto remaining = List();
  base::Value::Dict document;
  if (!ReadJsonDict(ProfileRoot().Append(kProfileOrderFile), &document)) {
    return remaining;
  }
  const auto* saved_order = document.FindList("Order");
  if (!saved_order) {
    return remaining;
  }

  std::vector<std::string> ordered;
  for (const auto& entry : *saved_order) {
    if (!entry.is_string()) {
      continue;
    }
    auto profile = std::ranges::find_if(remaining, [&](const auto& name) {
      return EqualsIgnoreCase(name, entry.GetString());
    });
    if (profile != remaining.end()) {
      ordered.push_back(std::move(*profile));
      remaining.erase(profile);
    }
  }
  ordered.insert(ordered.end(), remaining.begin(), remaining.end());
  return ordered;
}

bool ProfileManager::MoveInDisplayOrder(const std::string& identity,
                                        bool up,
                                        std::string* error) {
  auto lease = AcquireStartupLease(error);
  if (!lease) {
    return false;
  }
  auto order = ListInDisplayOrder();
  const auto profile = std::ranges::find(order, identity);
  if (profile == order.end()) {
    SetError(error, "账户配置不存在。");
    return false;
  }
  if ((up && profile == order.begin()) ||
      (!up && std::next(profile) == order.end())) {
    return true;
  }

  std::iter_swap(profile, profile + (up ? -1 : 1));
  base::Value::List entries;
  for (const auto& name : order) {
    entries.Append(name);
  }
  base::Value::Dict document;
  document.Set("Order", std::move(entries));
  const auto root = ProfileRoot();
  if (!base::CreateDirectory(root) ||
      !WriteJsonAtomically(root.Append(kProfileOrderFile), document)) {
    SetError(error, "无法保存配置顺序。");
    return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
// 路径
// ---------------------------------------------------------------------------

base::FilePath ProfileManager::ProfileDirectory(const std::string& name) const {
  std::string error;
  const std::string identity = ResolveName(name, &error);
  if (!error.empty()) {
    return base::FilePath();
  }
  const ProfileLocation location = ReadLocation(identity);
  if (!location.directory || location.directory->empty()) {
    return ProfileRoot().Append(ToPath(identity));
  }
  return MakeAbsolute(ToPath(*location.directory));
}

base::FilePath ProfileManager::LegacySettingsPath(
    const std::string& name) const {
  std::string error;
  const std::string identity = ResolveName(name, &error);
  if (!error.empty()) {
    return base::FilePath();
  }
  const std::string file_name =
      identity == kDefaultProfile ? "settings.json"
                                  : "settings." + identity + ".json";
  return program_directory_.Append(ToPath(file_name));
}

base::FilePath ProfileManager::SettingsPath(const std::string& name) const {
  std::string error;
  const std::string identity = ResolveName(name, &error);
  if (!error.empty()) {
    return base::FilePath();
  }
  const base::FilePath path =
      ProfileDirectory(identity).Append(FILE_PATH_LITERAL("settings.json"));
  const base::FilePath legacy = LegacySettingsPath(identity);
  // 还没迁移的旧配置，读的时候直接读旧位置。
  return !base::PathExists(path) && base::PathExists(legacy) ? legacy : path;
}

base::FilePath ProfileManager::CookiesDirectory(const std::string& name) const {
  std::string error;
  const std::string identity = ResolveName(name, &error);
  if (!error.empty()) {
    return base::FilePath();
  }
  const base::FilePath default_cookies =
      ProfileDirectory(identity).Append(FILE_PATH_LITERAL("WebView2"));
  if (ReadLocation(identity).cookies_co_located) {
    return default_cookies;
  }
  const base::FilePath settings_path = SettingsPath(identity);
  if (!base::PathExists(settings_path)) {
    return default_cookies;
  }
  base::Value::Dict settings;
  if (!ReadJsonDict(settings_path, &settings)) {
    return default_cookies;
  }
  std::string configured;
  if (const std::string* value = settings.FindString("CookiesDirectory")) {
    configured = TrimAscii(*value);
  }
  if (configured.empty()) {
    // 更早的版本只存 ProgramDataDirectory，Cookies 在它下面的 WebView2。
    if (const std::string* legacy = settings.FindString("ProgramDataDirectory");
        legacy && !TrimAscii(*legacy).empty()) {
      configured =
          ToUtf8(ToPath(*legacy).Append(FILE_PATH_LITERAL("WebView2")));
    }
  }
  if (configured.empty()) {
    return default_cookies;
  }
  return MakeAbsolute(ToPath(configured));
}

base::FilePath ProfileManager::CacheDirectory(const std::string& name) const {
  const base::FilePath default_cache =
      data_directory_.Append(FILE_PATH_LITERAL("Cache"));
  const base::FilePath settings_path = SettingsPath(name);
  if (!base::PathExists(settings_path)) {
    return default_cache;
  }
  base::Value::Dict settings;
  if (!ReadJsonDict(settings_path, &settings)) {
    return default_cache;
  }
  std::string configured;
  if (const std::string* value = settings.FindString("CacheDirectory")) {
    configured = TrimAscii(*value);
  }
  if (configured.empty()) {
    if (const std::string* legacy = settings.FindString("ProgramDataDirectory");
        legacy && !TrimAscii(*legacy).empty()) {
      configured = ToUtf8(ToPath(*legacy).Append(FILE_PATH_LITERAL("Cache")));
    }
  }
  if (configured.empty()) {
    return default_cache;
  }
  return MakeAbsolute(ToPath(configured));
}

bool ProfileManager::IsCacheShared(const std::string& name) const {
  std::string error;
  const std::string identity = ResolveName(name, &error);
  if (!error.empty()) {
    return false;
  }
  const base::FilePath target = CacheDirectory(identity);
  for (const std::string& other : List()) {
    if (EqualsIgnoreCase(other, identity)) {
      continue;
    }
    const base::FilePath candidate = CacheDirectory(other);
    if (ContainsPath(target, candidate) || ContainsPath(candidate, target)) {
      return true;
    }
  }
  return false;
}

// ---------------------------------------------------------------------------
// 位置注册表
// ---------------------------------------------------------------------------

ProfileLocation ProfileManager::ReadLocation(const std::string& name) const {
  ProfileLocation location;
  base::Value::Dict dict;
  if (!ReadJsonDict(LocationPath(name), &dict)) {
    return location;
  }
  if (const std::string* value = dict.FindString("Directory")) {
    if (!TrimAscii(*value).empty()) {
      location.directory = *value;
    }
  }
  if (const std::string* value = dict.FindString("DisplayName")) {
    location.display_name = *value;
  }
  if (const std::string* value = dict.FindString("PendingDirectory")) {
    if (!TrimAscii(*value).empty()) {
      location.pending_directory = *value;
    }
  }
  // 旧版写的是数字；也容忍字符串，免得以后换格式读不回来。
  if (const std::optional<int> mode = dict.FindInt("PendingMode")) {
    if (*mode >= 0 && *mode <= 2) {
      location.pending_mode = static_cast<ProfileRelocationMode>(*mode);
    }
  } else if (const std::string* text = dict.FindString("PendingMode")) {
    if (EqualsIgnoreCase(*text, "Move")) {
      location.pending_mode = ProfileRelocationMode::kMove;
    } else if (EqualsIgnoreCase(*text, "New")) {
      location.pending_mode = ProfileRelocationMode::kNew;
    } else if (EqualsIgnoreCase(*text, "Existing")) {
      location.pending_mode = ProfileRelocationMode::kExisting;
    }
  }
  if (const std::optional<bool> co_located = dict.FindBool("CookiesCoLocated")) {
    location.cookies_co_located = *co_located;
  }
  if (const std::string* value = dict.FindString("PendingCacheSource")) {
    if (!TrimAscii(*value).empty()) {
      location.pending_cache_source = *value;
    }
  }
  if (const std::string* value = dict.FindString("PendingCacheTarget")) {
    if (!TrimAscii(*value).empty()) {
      location.pending_cache_target = *value;
    }
  }
  return location;
}

bool ProfileManager::WriteLocation(const std::string& name,
                                   const ProfileLocation& location) {
  const base::FilePath path = LocationPath(name);
  if (!base::CreateDirectory(path.DirName())) {
    return false;
  }
  // 七个键全写、null 也写 null、枚举写数字 —— 与旧版逐字一致。
  base::Value::Dict dict;
  dict.Set("Directory", location.directory ? base::Value(*location.directory)
                                           : base::Value());
  dict.Set("DisplayName", location.display_name
                              ? base::Value(*location.display_name)
                              : base::Value());
  dict.Set("PendingDirectory",
           location.pending_directory ? base::Value(*location.pending_directory)
                                      : base::Value());
  dict.Set("PendingMode", static_cast<int>(location.pending_mode));
  dict.Set("CookiesCoLocated", location.cookies_co_located);
  dict.Set("PendingCacheSource",
           location.pending_cache_source
               ? base::Value(*location.pending_cache_source)
               : base::Value());
  dict.Set("PendingCacheTarget",
           location.pending_cache_target
               ? base::Value(*location.pending_cache_target)
               : base::Value());
  return WriteJsonAtomically(path, dict);
}

std::optional<std::string> ProfileManager::DisplayName(
    const std::string& name) const {
  std::string error;
  const std::string identity = ResolveName(name, &error);
  if (!error.empty()) {
    return std::nullopt;
  }
  return ReadLocation(identity).display_name;
}

bool ProfileManager::MatchesDisplayName(const std::string& identity,
                                        const std::string& name) const {
  const ProfileLocation location = ReadLocation(identity);
  if (location.display_name) {
    return EqualsIgnoreCase(TrimAscii(*location.display_name), name);
  }
  // 没设显示名的默认配置，四种语言的「默认配置」都算它。
  if (identity == kDefaultProfile) {
    for (const char* label : kDefaultProfileLabels) {
      if (EqualsIgnoreCase(label, name)) {
        return true;
      }
    }
    return false;
  }
  return EqualsIgnoreCase(identity, name);
}

// ---------------------------------------------------------------------------
// 启动配置
// ---------------------------------------------------------------------------

std::string ProfileManager::StartupProfileName() const {
  const base::FilePath path =
      data_directory_.Append(FILE_PATH_LITERAL("startup-profile.json"));
  base::Value::Dict dict;
  if (!ReadJsonDict(path, &dict)) {
    return kDefaultProfile;
  }
  const std::string* name = dict.FindString("Profile");
  if (!name || !IsValidName(*name)) {
    return kDefaultProfile;
  }
  for (const std::string& existing : List()) {
    if (EqualsIgnoreCase(existing, *name)) {
      return existing;
    }
  }
  return kDefaultProfile;
}

std::unique_ptr<ProfileLease> ProfileManager::AcquireStartupLease(
    std::string* error) const {
  const base::FilePath lock_directory =
      data_directory_.Append(FILE_PATH_LITERAL(".profile-locks"));
  if (!base::CreateDirectory(lock_directory)) {
    SetError(error, "无法创建配置锁目录：" + ToUtf8(lock_directory));
    return nullptr;
  }
  const base::FilePath path =
      lock_directory.Append(FILE_PATH_LITERAL("startup-profile.lock"));
  uint32_t lock_offset = 0;
  std::optional<base::File> file =
      TryLockFile(path, /*exclusive=*/true, &lock_offset, error);
  if (!file) {
    return nullptr;
  }
  return std::unique_ptr<ProfileLease>(
      new ProfileLease(std::move(*file), /*exclusive=*/true, lock_offset));
}

bool ProfileManager::SetStartupProfile(const std::string& name,
                                       std::string* error) {
  std::string resolve_error;
  const std::string identity = ResolveName(name, &resolve_error);
  if (!resolve_error.empty()) {
    SetError(error, resolve_error);
    return false;
  }
  std::unique_ptr<ProfileLease> registry_lease = AcquireStartupLease(error);
  if (!registry_lease) {
    return false;
  }
  // 排除并发删除；正在运行的配置允许被设为默认。
  std::unique_ptr<ProfileLease> profile_lease =
      AcquireLease(identity, /*exclusive=*/false, error);
  if (!profile_lease) {
    return false;
  }
  const std::vector<std::string> profiles = List();
  if (std::find_if(profiles.begin(), profiles.end(),
                   [&identity](const std::string& candidate) {
                     return EqualsIgnoreCase(candidate, identity);
                   }) == profiles.end()) {
    SetError(error, "账户配置不存在。");
    return false;
  }
  if (!base::CreateDirectory(data_directory_)) {
    SetError(error, "无法创建数据目录：" + ToUtf8(data_directory_));
    return false;
  }
  base::Value::Dict dict;
  dict.Set("Profile", identity);
  if (!WriteJsonAtomically(
          data_directory_.Append(FILE_PATH_LITERAL("startup-profile.json")),
          dict)) {
    SetError(error, "无法写入启动配置记录。");
    return false;
  }
  return true;
}

std::string ProfileManager::ResolveStartupProfile(
    const std::vector<std::string>& arguments,
    std::string* error) const {
  for (size_t index = 0; index + 1 < arguments.size(); ++index) {
    if (!EqualsIgnoreCase(arguments[index], "--profile")) {
      continue;
    }
    const std::string name = TrimAscii(arguments[index + 1]);
    std::string resolve_error;
    const std::string identity = ResolveProfileArgument(name, &resolve_error);
    if (!resolve_error.empty()) {
      SetError(error, resolve_error);
      return StartupProfileName();
    }
    return identity;
  }
  return StartupProfileName();
}

std::string ProfileManager::ResolveProfileArgument(const std::string& name,
                                                   std::string* error) const {
  std::string normalized;
  if (!IsValidDisplayName(name, &normalized)) {
    SetError(error, "用户配置名须为 1–48 个字符，不能包含控制字符。");
    return std::string();
  }
  const std::vector<std::string> profiles = List();
  std::string identity;
  for (const std::string& candidate : profiles) {
    if (EqualsIgnoreCase(candidate, normalized)) {
      identity = candidate;
      break;
    }
  }
  // 固定标识（Default 或 Account_<guid>）即使在旧标签重名时也依然可用。
  if (!identity.empty() &&
      (identity == kDefaultProfile || IsGeneratedIdentity(identity))) {
    return identity;
  }
  std::vector<std::string> matches;
  for (const std::string& candidate : profiles) {
    if (MatchesDisplayName(candidate, normalized)) {
      matches.push_back(candidate);
    }
  }
  if (matches.size() > 1) {
    SetError(error,
             "存在多个同名配置，请在用户配置管理中改名，或使用配置固定标识启动。");
    return std::string();
  }
  if (matches.size() == 1) {
    return matches[0];
  }
  if (!identity.empty()) {
    return identity;
  }
  std::string resolve_error;
  const std::string resolved = ResolveName(normalized, &resolve_error);
  if (!resolve_error.empty()) {
    SetError(error, resolve_error);
    return std::string();
  }
  return resolved;
}

// ---------------------------------------------------------------------------
// 租约
// ---------------------------------------------------------------------------

std::unique_ptr<ProfileLease> ProfileManager::AcquireLease(
    const std::string& name,
    bool exclusive,
    std::string* error) const {
  std::string resolve_error;
  const std::string identity = ResolveName(name, &resolve_error);
  if (!resolve_error.empty()) {
    SetError(error, resolve_error);
    return nullptr;
  }
  const base::FilePath lock_directory =
      data_directory_.Append(FILE_PATH_LITERAL(".profile-locks"));
  if (!base::CreateDirectory(lock_directory)) {
    SetError(error, "无法创建配置锁目录：" + ToUtf8(lock_directory));
    return nullptr;
  }
  const base::FilePath path =
      lock_directory.Append(ToPath(identity + ".lock"));
  uint32_t lock_offset = 0;
  std::optional<base::File> file =
      TryLockFile(path, exclusive, &lock_offset, error);
  if (!file) {
    return nullptr;
  }
  return std::unique_ptr<ProfileLease>(
      new ProfileLease(std::move(*file), exclusive, lock_offset));
}

bool ProfileManager::IsInUse(const std::string& name) const {
  std::string error;
  std::unique_ptr<ProfileLease> lease =
      AcquireLease(name, /*exclusive=*/true, &error);
  return lease == nullptr;
}

// ---------------------------------------------------------------------------
// 迁移与增改
// ---------------------------------------------------------------------------

bool ProfileManager::MigrateLegacyProfile(const std::string& name,
                                          std::string* error) {
  std::string resolve_error;
  const std::string identity = ResolveName(name, &resolve_error);
  if (!resolve_error.empty()) {
    SetError(error, resolve_error);
    return false;
  }
  const base::FilePath directory = ProfileDirectory(identity);
  const base::FilePath target =
      directory.Append(FILE_PATH_LITERAL("settings.json"));
  const base::FilePath legacy = LegacySettingsPath(identity);
  if (base::PathExists(target) || !base::PathExists(legacy)) {
    return true;
  }
  std::unique_ptr<ProfileLease> lease =
      AcquireLease(identity, /*exclusive=*/true, error);
  if (!lease) {
    return false;
  }
  // 拿到锁之后再确认一次，避免两个实例同时迁移。
  if (base::PathExists(target) || !base::PathExists(legacy)) {
    return true;
  }
  base::Value::Dict settings;
  if (!ReadJsonDict(legacy, &settings)) {
    SetError(error, "旧版配置文件不是合法 JSON：" + ToUtf8(legacy));
    return false;
  }
  if (!base::CreateDirectory(directory)) {
    SetError(error, "无法创建配置目录：" + ToUtf8(directory));
    return false;
  }
  const std::string* cookies = settings.FindString("CookiesDirectory");
  const std::string* program_data = settings.FindString("ProgramDataDirectory");
  const bool cookies_empty = !cookies || TrimAscii(*cookies).empty();
  const bool program_data_empty =
      !program_data || TrimAscii(*program_data).empty();
  if (cookies_empty && program_data_empty) {
    settings.Set("CookiesDirectory",
                 ToUtf8(data_directory_.Append(FILE_PATH_LITERAL("Profiles"))
                            .Append(ToPath(identity))));
  }
  std::string json;
  if (!DictToJson(settings, &json) || !WriteFileAtomically(target, json)) {
    SetError(error, "无法写入迁移后的配置：" + ToUtf8(target));
    return false;
  }
  base::DeleteFile(legacy);

  // 首次运行向导的标记文件跟着配置一起搬。
  const base::FilePath old_flag = program_directory_.Append(
      ToPath("welcome-pending." + identity + ".flag"));
  const base::FilePath new_flag =
      directory.Append(ToPath("welcome-pending." + identity + ".flag"));
  if (base::PathExists(old_flag) && !base::PathExists(new_flag)) {
    base::Move(old_flag, new_flag);
  }
  return true;
}

bool ProfileManager::EnsureUniqueDisplayName(
    const std::string& display_name,
    const std::optional<std::string>& except,
    std::string* error) const {
  for (const std::string& profile : List()) {
    if (except && EqualsIgnoreCase(profile, *except)) {
      continue;
    }
    if (EqualsIgnoreCase(profile, display_name) ||
        MatchesDisplayName(profile, display_name)) {
      SetError(error, "该账户配置已存在。");
      return false;
    }
  }
  return true;
}

bool ProfileManager::CreateCore(const std::string& identity,
                                AppLanguage language,
                                std::string* error) {
  for (const std::string& profile : List()) {
    if (EqualsIgnoreCase(profile, identity)) {
      SetError(error, "该账户配置已存在。");
      return false;
    }
  }
  std::unique_ptr<ProfileLease> lease =
      AcquireLease(identity, /*exclusive=*/true, error);
  if (!lease) {
    return false;
  }
  const base::FilePath directory = ProfileDirectory(identity);
  const base::FilePath settings_path =
      directory.Append(FILE_PATH_LITERAL("settings.json"));
  const base::FilePath bookmarks_path =
      directory.Append(FILE_PATH_LITERAL("bookmarks.json"));
  if (base::PathExists(settings_path)) {
    SetError(error, "该账户配置已存在。");
    return false;
  }
  if (!base::CreateDirectory(directory)) {
    SetError(error, "无法创建配置目录：" + ToUtf8(directory));
    return false;
  }
  AppSettings settings;
  settings.language = language;
  // 新配置的 Cookies 一律落在自己目录下，绝不从当前账户复制登录状态。
  settings.cookies_directory = ToUtf8(
      directory.Append(FILE_PATH_LITERAL("WebView2")));

  std::string write_error;
  if (!SaveBookmarks(bookmarks_path, settings.bookmarks, &write_error)) {
    SetError(error, "无法写入书签文件：" + write_error);
    return false;
  }
  if (!SaveSettings(settings_path, settings, &write_error)) {
    SetError(error, "无法写入配置文件：" + write_error);
    return false;
  }
  return true;
}

bool ProfileManager::Create(const std::string& name,
                            AppLanguage language,
                            std::string* error) {
  std::string resolve_error;
  const std::string identity = ResolveName(TrimAscii(name), &resolve_error);
  if (!resolve_error.empty()) {
    SetError(error, resolve_error);
    return false;
  }
  std::unique_ptr<ProfileLease> registry_lease = AcquireStartupLease(error);
  if (!registry_lease) {
    return false;
  }
  if (!EnsureUniqueDisplayName(identity, std::nullopt, error)) {
    return false;
  }
  return CreateCore(identity, language, error);
}

std::optional<std::string> ProfileManager::CreateNamedProfile(
    const std::string& display_name,
    AppLanguage language,
    std::string* error) {
  std::string normalized;
  if (!IsValidDisplayName(display_name, &normalized)) {
    SetError(error, "用户配置名须为 1–48 个字符，不能包含控制字符。");
    return std::nullopt;
  }
  std::unique_ptr<ProfileLease> registry_lease = AcquireStartupLease(error);
  if (!registry_lease) {
    return std::nullopt;
  }
  if (!EnsureUniqueDisplayName(normalized, std::nullopt, error)) {
    return std::nullopt;
  }
  const std::string identity = "Account_" + RandomId();
  if (!CreateCore(identity, language, error)) {
    return std::nullopt;
  }
  if (!RenameCore(identity, normalized, error)) {
    return std::nullopt;
  }
  return identity;
}

bool ProfileManager::RenameCore(const std::string& identity,
                                const std::string& display_name,
                                std::string* error) {
  // 显示名不参与身份、目录名或租约，改它只动位置注册表。
  ProfileLocation location = ReadLocation(identity);
  location.display_name = display_name;
  if (!WriteLocation(identity, location)) {
    SetError(error, "无法写入配置位置记录。");
    return false;
  }
  return true;
}

bool ProfileManager::Rename(const std::string& name,
                            const std::string& display_name,
                            std::string* error) {
  std::string resolve_error;
  const std::string identity = ResolveName(name, &resolve_error);
  if (!resolve_error.empty()) {
    SetError(error, resolve_error);
    return false;
  }
  std::string normalized;
  if (!IsValidDisplayName(display_name, &normalized)) {
    SetError(error, "用户配置名须为 1–48 个字符，不能包含控制字符。");
    return false;
  }
  std::unique_ptr<ProfileLease> registry_lease = AcquireStartupLease(error);
  if (!registry_lease) {
    return false;
  }
  std::unique_ptr<ProfileLease> profile_lease =
      AcquireLease(identity, /*exclusive=*/false, error);
  if (!profile_lease) {
    return false;
  }
  if (!EnsureUniqueDisplayName(normalized, identity, error)) {
    return false;
  }
  return RenameCore(identity, normalized, error);
}

// ---------------------------------------------------------------------------
// 目录迁移（E5）
// ---------------------------------------------------------------------------

std::optional<std::string> ProfileManager::PendingRelocation(
    const std::string& name) const {
  std::string resolve_error;
  const std::string identity = ResolveName(name, &resolve_error);
  if (!resolve_error.empty()) {
    return std::nullopt;
  }
  return ReadLocation(identity).pending_directory;
}

std::optional<ProfileRelocationMode> ProfileManager::PendingRelocationMode(
    const std::string& name) const {
  std::string resolve_error;
  const std::string identity = ResolveName(name, &resolve_error);
  if (!resolve_error.empty()) {
    return std::nullopt;
  }
  const ProfileLocation location = ReadLocation(identity);
  if (!location.pending_directory) {
    return std::nullopt;
  }
  return location.pending_mode;
}

bool ProfileManager::ScheduleRelocation(const std::string& name,
                                        const base::FilePath& selected_directory,
                                        ProfileRelocationMode mode,
                                        std::string* error) {
  std::string resolve_error;
  const std::string identity = ResolveName(name, &resolve_error);
  if (!resolve_error.empty()) {
    SetError(error, resolve_error);
    return false;
  }
  // 旧版一律先 GetFullPath 再比较；这里不对相对路径做展开，直接拒绝，
  // 免得「相对于谁」产生歧义。
  if (!selected_directory.IsAbsolute()) {
    SetError(error, "请选择完整的绝对路径。");
    return false;
  }
  const base::FilePath source =
      MakeAbsolute(ProfileDirectory(identity)).StripTrailingSeparators();
  const base::FilePath target =
      MakeAbsolute(selected_directory).StripTrailingSeparators();

  // 缓存落在配置目录里时，整体搬移会把缓存一起带走，旧版明确拒绝。
  if (mode == ProfileRelocationMode::kMove &&
      ContainsPath(source, CacheDirectory(identity))) {
    SetError(error, "当前缓存位于配置目录内，请先将缓存改到独立目录。");
    return false;
  }

  // 选回原目录：撤销待办即可，不写任何数据。
  if (EqualsIgnoreCase(ToUtf8(source), ToUtf8(target))) {
    ProfileLocation existing = ReadLocation(identity);
    if (existing.pending_directory) {
      existing.pending_directory = std::nullopt;
      if (!WriteLocation(identity, existing)) {
        SetError(error, "无法写入配置位置记录。");
        return false;
      }
    }
    return true;
  }

  if (IsUncPath(target) || ContainsPath(source, target) ||
      ContainsPath(target, source) ||
      (!program_directory_.empty() && ContainsPath(target, program_directory_))) {
    SetError(error,
             "不能选择程序根目录或其父目录，也不能让新旧配置目录互相包含。");
    return false;
  }

  if (mode == ProfileRelocationMode::kExisting) {
    if (!base::PathExists(target.Append(FILE_PATH_LITERAL("settings.json")))) {
      SetError(error, "所选目录中没有用户配置文件。");
      return false;
    }
    if (!ValidateExistingConfiguration(target, error)) {
      return false;
    }
  } else if (!DirectoryIsEmpty(target)) {
    SetError(error, "请选择空文件夹，避免覆盖已有资料。");
    return false;
  }

  if (!EnsureNoLinkedAncestor(target, "不能使用链接或重定向的文件夹。",
                              error)) {
    return false;
  }

  // 接管另一个已登记配置的目录时，把它的位置文件原样重写一遍：
  // 保证该目录仍然归它所有，不会因为多了一个引用就从菜单里消失。
  if (mode == ProfileRelocationMode::kExisting) {
    for (const std::string& other : List()) {
      if (EqualsIgnoreCase(other, identity)) {
        continue;
      }
      if (EqualsIgnoreCase(ToUtf8(MakeAbsolute(ProfileDirectory(other))),
                           ToUtf8(target))) {
        WriteLocation(other, ReadLocation(other));
      }
    }
  }

  ProfileLocation location = ReadLocation(identity);
  location.pending_directory = ToUtf8(target);
  location.pending_mode = mode;
  if (!WriteLocation(identity, location)) {
    SetError(error, "无法写入配置位置记录。");
    return false;
  }
  return true;
}

bool ProfileManager::TryCompletePendingRelocation(const std::string& name,
                                                  std::string* error) {
  std::string resolve_error;
  const std::string identity = ResolveName(name, &resolve_error);
  if (!resolve_error.empty()) {
    SetError(error, resolve_error);
    return false;
  }
  if (!ReadLocation(identity).pending_directory) {
    return false;
  }

  // 独占租约：任何一个共享租约（即仍在运行的实例）存在时都拿不到，
  // 迁移顺延到下次启动。旧版同样是「等所有实例退出」。
  std::unique_ptr<ProfileLease> lease =
      AcquireLease(identity, /*exclusive=*/true, error);
  if (!lease) {
    return false;
  }

  // 拿到锁后重读，避免两个进程同时收尾。
  ProfileLocation location = ReadLocation(identity);
  if (!location.pending_directory) {
    return false;
  }
  const base::FilePath source =
      MakeAbsolute(ProfileDirectory(identity)).StripTrailingSeparators();
  const base::FilePath target =
      MakeAbsolute(ToPath(*location.pending_directory)).StripTrailingSeparators();
  const std::string link_error = "不能使用链接或重定向的文件夹。";
  if (!EnsureNoLinkedAncestor(source, link_error, error) ||
      !EnsureNoLinkedAncestor(target, link_error, error)) {
    return false;
  }

  const auto finalize = [&](ProfileLocation updated) {
    updated.directory = ToUtf8(target);
    updated.pending_directory = std::nullopt;
    updated.cookies_co_located = true;
    if (!WriteLocation(identity, updated)) {
      SetError(error, "无法写入配置位置记录。");
      return false;
    }
    return true;
  };

  if (location.pending_mode == ProfileRelocationMode::kExisting) {
    if (!base::PathExists(target.Append(FILE_PATH_LITERAL("settings.json")))) {
      SetError(error, "所选目录中没有用户配置文件。");
      return false;
    }
    if (!ValidateExistingConfiguration(target, error)) {
      return false;
    }
    return finalize(location);
  }

  if (location.pending_mode == ProfileRelocationMode::kNew) {
    if (!DirectoryIsEmpty(target)) {
      SetError(error, "目标配置文件夹不再为空，请重新选择位置。");
      return false;
    }
    // 新配置沿用当前配置的界面语言，但不带任何登录状态/书签。
    AppLanguage language = AppLanguage::kSimplifiedChinese;
    base::Value::Dict old_settings;
    if (ReadJsonDict(SettingsPath(identity), &old_settings)) {
      if (const std::string* saved = old_settings.FindString("Language")) {
        for (size_t i = 0; i < std::size(kAppLanguageNames); ++i) {
          if (*saved == kAppLanguageNames[i]) {
            language = static_cast<AppLanguage>(i);
            break;
          }
        }
      }
    }
    if (!base::CreateDirectory(target)) {
      SetError(error, "无法创建目标配置目录：" + ToUtf8(target));
      return false;
    }
    AppSettings fresh;
    fresh.language = language;
    // Carry only onboarding preferences, never bookmarks or browser data.
    std::string preference_error;
    if (auto current = LoadSettings(SettingsPath(identity), &preference_error)) {
      fresh.cache_directory = current->cache_directory;
      fresh.local_cache_enabled = current->local_cache_enabled;
      fresh.high_dpi_optimization_enabled = current->high_dpi_optimization_enabled;
      fresh.home_url = current->home_url;
    }
    fresh.cookies_directory =
        ToUtf8(target.Append(FILE_PATH_LITERAL("WebView2")));
    std::string write_error;
    if (!SaveBookmarks(target.Append(FILE_PATH_LITERAL("bookmarks.json")),
                       fresh.bookmarks, &write_error)) {
      SetError(error, "无法写入书签文件：" + write_error);
      return false;
    }
    if (!SaveSettings(target.Append(FILE_PATH_LITERAL("settings.json")), fresh,
                      &write_error)) {
      SetError(error, "无法写入配置文件：" + write_error);
      return false;
    }
    return finalize(location);
  }

  // ---- Move ----
  const base::FilePath marker =
      target.Append(ToPath(std::string(kRelocationMarker)));
  const base::FilePath target_settings =
      target.Append(FILE_PATH_LITERAL("settings.json"));
  // 上次复制已经完成、只差改注册表：源目录没了但目标完整，直接收尾。
  if (!base::DirectoryExists(source) && base::PathExists(marker) &&
      base::PathExists(target_settings)) {
    if (!finalize(location)) {
      return false;
    }
    base::DeleteFile(marker);
    return true;
  }
  if (!DirectoryIsEmpty(target) && !base::PathExists(marker)) {
    SetError(error, "目标配置文件夹不再为空，请重新选择位置。");
    return false;
  }

  const base::FilePath source_cookies = CookiesDirectory(identity);
  const base::FilePath target_cookies =
      target.Append(FILE_PATH_LITERAL("WebView2"));
  const base::FilePath source_cache = CacheDirectory(identity);
  if (ContainsPath(source, source_cache)) {
    SetError(error, "当前缓存位于配置目录内，请先将缓存改到独立目录。");
    return false;
  }
  if (ContainsPath(target, source_cache) ||
      ContainsPath(source_cache, target)) {
    SetError(error, "新配置目录与缓存目录重叠。");
    return false;
  }
  if (!ValidateProfileFolderDeletion(identity, source, /*delete_cache=*/false,
                                     error)) {
    return false;
  }
  const bool separate_cookies =
      !ContainsPath(source, source_cookies) &&
      base::DirectoryExists(source_cookies);
  if (separate_cookies &&
      !ValidateDataDeletion(identity, source_cookies, /*cache=*/false, error)) {
    return false;
  }

  if (!base::CreateDirectory(target)) {
    SetError(error, "无法创建目标配置目录：" + ToUtf8(target));
    return false;
  }
  if (!base::PathExists(marker) &&
      base::WriteFile(marker, identity) < 0) {
    SetError(error, "无法写入迁移标记：" + ToUtf8(marker));
    return false;
  }

  if (!CopyDirectoryRecursive(source, target, error)) {
    return false;
  }
  if (separate_cookies &&
      !CopyDirectoryRecursive(source_cookies, target_cookies, error)) {
    return false;
  }

  // 目标 settings.json 指向自己的 WebView2；旧的 ProgramDataDirectory 清空
  // （旧版把它标成 [Obsolete]，只在读取时兼容）。
  base::Value::Dict target_dict;
  if (!ReadJsonDict(target_settings, &target_dict)) {
    SetError(error, "目标配置缺少 settings.json。");
    return false;
  }
  target_dict.Set("CookiesDirectory", ToUtf8(target_cookies));
  target_dict.Set("ProgramDataDirectory", std::string());
  std::string json;
  if (!DictToJson(target_dict, &json) ||
      !WriteFileAtomically(target_settings, json)) {
    SetError(error, "无法写入迁移后的配置：" + ToUtf8(target_settings));
    return false;
  }

  if (separate_cookies && base::DirectoryExists(source_cookies) &&
      !base::DeletePathRecursively(source_cookies)) {
    SetError(error, "无法删除旧 Cookies 目录：" + ToUtf8(source_cookies));
    return false;
  }
  if (base::DirectoryExists(source) &&
      !base::DeletePathRecursively(source)) {
    SetError(error, "无法删除旧配置目录：" + ToUtf8(source));
    return false;
  }

  if (!finalize(location)) {
    return false;
  }
  base::DeleteFile(marker);
  return true;
}

bool ProfileManager::ScheduleCacheCopy(const std::string& name,
                                       const base::FilePath& source,
                                       const base::FilePath& target,
                                       std::string* error) {
  std::string resolve_error;
  const std::string identity = ResolveName(name, &resolve_error);
  if (!resolve_error.empty()) {
    SetError(error, resolve_error);
    return false;
  }
  const base::FilePath full_source =
      MakeAbsolute(source).StripTrailingSeparators();
  const base::FilePath full_target =
      MakeAbsolute(target).StripTrailingSeparators();
  ProfileLocation location = ReadLocation(identity);

  // 先跟待完成的配置目录迁移对齐：缓存目标不能落在将来的配置目录里，
  // 也不能把将来的配置目录包进去。
  if (location.pending_directory) {
    const base::FilePath future_profile = MakeAbsolute(
        ToPath(*location.pending_directory)).StripTrailingSeparators();
    if (ContainsPath(future_profile, full_target) ||
        ContainsPath(full_target, future_profile)) {
      SetError(error, "用户配置目录与缓存目录不能重叠。");
      return false;
    }
  }

  // 选回当前目录：撤销待办即可，不写任何数据。
  if (EqualsIgnoreCase(ToUtf8(full_source), ToUtf8(full_target))) {
    location.pending_cache_source = std::nullopt;
    location.pending_cache_target = std::nullopt;
    if (!WriteLocation(identity, location)) {
      SetError(error, "无法写入配置位置记录。");
      return false;
    }
    return true;
  }

  const base::FilePath profile_directory =
      MakeAbsolute(ProfileDirectory(identity)).StripTrailingSeparators();
  if (IsUncPath(full_target) || ContainsPath(full_source, full_target) ||
      ContainsPath(full_target, full_source) ||
      ContainsPath(profile_directory, full_target) ||
      ContainsPath(full_target, profile_directory)) {
    SetError(error, "缓存目录不能与原缓存或当前配置目录重叠。");
    return false;
  }
  if (!EnsureNoLinkedAncestor(full_target, "不能使用链接或重定向的文件夹。",
                              error)) {
    return false;
  }

  for (const std::string& other : List()) {
    if (!EqualsIgnoreCase(other, identity)) {
      const base::FilePath other_profile =
          MakeAbsolute(ProfileDirectory(other)).StripTrailingSeparators();
      if (ContainsPath(full_target, other_profile) ||
          ContainsPath(other_profile, full_target)) {
        SetError(error, "目标文件夹与其他账户或缓存目录重叠。");
        return false;
      }
    }
    const base::FilePath cookies = CookiesDirectory(other);
    if (ContainsPath(full_target, cookies) || ContainsPath(cookies, full_target)) {
      SetError(error, "缓存目录不能与 Cookies 目录重叠。");
      return false;
    }
  }

  location.pending_cache_source = ToUtf8(full_source);
  location.pending_cache_target = ToUtf8(full_target);
  if (!WriteLocation(identity, location)) {
    SetError(error, "无法写入配置位置记录。");
    return false;
  }
  return true;
}

void ProfileManager::CancelCacheCopy(const std::string& name) {
  std::string resolve_error;
  const std::string identity = ResolveName(name, &resolve_error);
  if (!resolve_error.empty()) {
    return;
  }
  ProfileLocation location = ReadLocation(identity);
  if (!location.pending_cache_source && !location.pending_cache_target) {
    return;
  }
  location.pending_cache_source = std::nullopt;
  location.pending_cache_target = std::nullopt;
  WriteLocation(identity, location);
}

bool ProfileManager::TryCompletePendingCacheCopy(const std::string& name,
                                                 std::string* error) {
  std::string resolve_error;
  const std::string identity = ResolveName(name, &resolve_error);
  if (!resolve_error.empty()) {
    SetError(error, resolve_error);
    return false;
  }
  ProfileLocation location = ReadLocation(identity);
  if (!location.pending_cache_source || !location.pending_cache_target) {
    return false;
  }
  const base::FilePath source =
      MakeAbsolute(ToPath(*location.pending_cache_source))
          .StripTrailingSeparators();
  const base::FilePath target =
      MakeAbsolute(ToPath(*location.pending_cache_target))
          .StripTrailingSeparators();

  std::unique_ptr<ProfileLease> lease =
      AcquireLease(identity, /*exclusive=*/true, error);
  if (!lease) {
    return false;
  }

  // 源缓存正被别的账户共用且那个账户还在跑：现在复制会漏掉它后续写入的
  // 文件，顺延到下次启动。
  for (const std::string& other : List()) {
    if (EqualsIgnoreCase(other, identity)) {
      continue;
    }
    if (EqualsIgnoreCase(ToUtf8(MakeAbsolute(CacheDirectory(other))
                                    .StripTrailingSeparators()),
                         ToUtf8(source)) &&
        IsInUse(other)) {
      SetError(error, "共享缓存仍被其他账户使用，稍后重启将继续复制。");
      return false;
    }
  }

  if (base::DirectoryExists(source)) {
    if (!CopyDirectoryRecursive(source, target, error, /*overwrite=*/false)) {
      return false;
    }
  } else {
    if (!EnsureNoLinkedAncestor(target, "不能使用链接或重定向的文件夹。",
                                error)) {
      return false;
    }
    if (!base::CreateDirectory(target)) {
      SetError(error, "无法创建新的缓存目录：" + ToUtf8(target));
      return false;
    }
  }

  const base::FilePath settings_path = SettingsPath(identity);
  base::Value::Dict settings;
  if (!ReadJsonDict(settings_path, &settings)) {
    SetError(error, "无法读取配置文件：" + ToUtf8(settings_path));
    return false;
  }
  settings.Set("CacheDirectory", ToUtf8(target));
  std::string json;
  if (!DictToJson(settings, &json) ||
      !WriteFileAtomically(settings_path, json)) {
    SetError(error, "无法写入配置文件的缓存目录：" + ToUtf8(settings_path));
    return false;
  }

  location.pending_cache_source = std::nullopt;
  location.pending_cache_target = std::nullopt;
  if (!WriteLocation(identity, location)) {
    SetError(error, "无法写入配置位置记录。");
    return false;
  }
  return true;
}

bool ProfileManager::Delete(const std::string& name,
                            bool delete_cache,
                            std::string* error) {
  std::string resolve_error;
  const std::string identity = ResolveName(name, &resolve_error);
  if (!resolve_error.empty()) {
    SetError(error, resolve_error);
    return false;
  }

  // 注册表写锁：和「切换默认启动配置」串行，避免删到一半又被写回默认。
  std::unique_ptr<ProfileLease> registry_lease = AcquireStartupLease(error);
  if (!registry_lease) {
    return false;
  }
  if (EqualsIgnoreCase(identity, kDefaultProfile) ||
      EqualsIgnoreCase(identity, StartupProfileName())) {
    SetError(error, "默认配置不能删除。");
    return false;
  }
  // 还没迁移的旧配置也要能删：先按幂等规则搬进标准布局。
  if (!MigrateLegacyProfile(identity, error)) {
    return false;
  }
  // 只要还有任何实例持有共享租约，独占租约就拿不到——正在用的配置不会被删。
  std::unique_ptr<ProfileLease> lease =
      AcquireLease(identity, /*exclusive=*/true, error);
  if (!lease) {
    return false;
  }

  if (!base::PathExists(SettingsPath(identity))) {
    SetError(error, "账户配置不存在。");
    return false;
  }
  const base::FilePath profile_directory =
      MakeAbsolute(ProfileDirectory(identity)).StripTrailingSeparators();
  const base::FilePath original_directory =
      MakeAbsolute(ProfileRoot().Append(ToPath(identity)))
          .StripTrailingSeparators();
  const bool relocated =
      !EqualsIgnoreCase(ToUtf8(original_directory), ToUtf8(profile_directory));
  if (!ValidateProfileFolderDeletion(identity, profile_directory, delete_cache,
                                     error)) {
    return false;
  }
  if (relocated && base::DirectoryExists(original_directory) &&
      !ValidateProfileFolderDeletion(identity, original_directory, delete_cache,
                                     error)) {
    return false;
  }
  const base::FilePath cookies = CookiesDirectory(identity);
  if (!ValidateDataDeletion(identity, cookies, /*cache=*/false, error)) {
    return false;
  }
  const base::FilePath cache = CacheDirectory(identity);
  if (delete_cache) {
    if (IsCacheShared(identity)) {
      SetError(error, "缓存正在被其他配置共用，不能删除。");
      return false;
    }
    if (!ValidateDataDeletion(identity, cache, /*cache=*/true, error)) {
      return false;
    }
  }

  // 先删数据、最后删配置目录：任何一步失败都留下还能重试的配置。
  if (delete_cache && base::DirectoryExists(cache) &&
      !base::DeletePathRecursively(cache)) {
    SetError(error, "无法删除缓存目录：" + ToUtf8(cache));
    return false;
  }
  if (base::DirectoryExists(cookies) && !base::DeletePathRecursively(cookies)) {
    SetError(error, "无法删除 Cookies 目录：" + ToUtf8(cookies));
    return false;
  }
  if (base::DirectoryExists(profile_directory) &&
      !base::DeletePathRecursively(profile_directory)) {
    SetError(error, "无法删除配置目录：" + ToUtf8(profile_directory));
    return false;
  }
  if (relocated && base::DirectoryExists(original_directory) &&
      !base::DeletePathRecursively(original_directory)) {
    SetError(error, "无法删除旧配置目录：" + ToUtf8(original_directory));
    return false;
  }
  base::DeleteFile(LocationPath(identity));
  return true;
}

bool ProfileManager::ValidateProfileFolderDeletion(
    const std::string& identity,
    const base::FilePath& target,
    bool delete_cache,
    std::string* error) const {
  const std::string message = "配置文件夹包含共享资料或路径不安全，无法删除。";
  const base::FilePath resolved =
      MakeAbsolute(target).StripTrailingSeparators();
  const base::FilePath root = MakeAbsolute(ProfileRoot());

  // 用户显式登记过的外部目录可以删；其余只允许 Profiles 根的直接子目录。
  const ProfileLocation location = ReadLocation(identity);
  const bool external =
      location.directory.has_value() &&
      EqualsIgnoreCase(
          ToUtf8(MakeAbsolute(ToPath(*location.directory))),
          ToUtf8(resolved)) &&
      !ContainsPath(resolved, program_directory_) &&
      !ContainsPath(resolved, data_directory_);
  if (!external) {
    base::FilePath parent = resolved.DirName();
    const bool directly_under_root = EqualsIgnoreCase(
        ToUtf8(parent.StripTrailingSeparators()),
        ToUtf8(base::FilePath(root).StripTrailingSeparators()));
    if (!ContainsPath(root, resolved) ||
        EqualsIgnoreCase(ToUtf8(resolved), ToUtf8(root)) ||
        !directly_under_root) {
      SetError(error, message);
      return false;
    }
  }

  if (!EnsureNoLinkedAncestor(resolved, message, error) ||
      ContainsLinkedEntry(resolved, message, error)) {
    return false;
  }

  // 配置目录里不能装着别的账户的缓存 / Cookies / 旧版数据目录。
  // 自己的 Cookies 跟着配置走，可以删；自己的缓存只在明确要求时跳过。
  for (const std::string& profile : List()) {
    base::Value::Dict settings;
    if (!ReadJsonDict(SettingsPath(profile), &settings)) {
      continue;  // 坏文件仍然可以删。
    }
    for (const char* key :
         {"CacheDirectory", "CookiesDirectory", "ProgramDataDirectory"}) {
      const bool own = EqualsIgnoreCase(profile, identity);
      if (own && std::string(key) == "CookiesDirectory") {
        continue;
      }
      if (own && delete_cache && std::string(key) == "CacheDirectory") {
        continue;
      }
      const std::string* value = settings.FindString(key);
      if (!value || TrimAscii(*value).empty()) {
        continue;
      }
      if (ContainsPath(resolved, MakeAbsolute(ToPath(*value)))) {
        SetError(error, message);
        return false;
      }
    }
  }
  return true;
}

bool ProfileManager::ValidateDataDeletion(const std::string& identity,
                                          const base::FilePath& target,
                                          bool cache,
                                          std::string* error) const {
  const std::string message = "账户资料目录不安全，无法删除。";
  const base::FilePath resolved =
      MakeAbsolute(target).StripTrailingSeparators();
  const base::FilePath profile_directory = ProfileDirectory(identity);

  std::vector<base::FilePath> protected_directories = {
      PathRootOf(resolved), program_directory_, data_directory_,
      base::GetHomeDir()};
  base::FilePath path;
  if (base::PathService::Get(base::DIR_LOCAL_APP_DATA, &path)) {
    protected_directories.push_back(path);
  }
  if (base::PathService::Get(base::DIR_APP_DATA, &path)) {
    protected_directories.push_back(path);
  }
  for (const base::FilePath& protected_directory : protected_directories) {
    if (protected_directory.empty()) {
      continue;
    }
    // 目标是这些目录本身或其祖先 → 一删就把系统/用户资料带走。
    if (ContainsPath(resolved, protected_directory)) {
      SetError(error, message);
      return false;
    }
  }
  const base::FilePath windows_directory = WindowsDirectory();
  if (ContainsPath(resolved, profile_directory) ||
      (ContainsPath(program_directory_, resolved) &&
       !ContainsPath(profile_directory, resolved)) ||
      (!windows_directory.empty() &&
       ContainsPath(windows_directory, resolved)) ||
      IsUncPath(resolved)) {
    SetError(error, message);
    return false;
  }
  if (!EnsureNoLinkedAncestor(resolved, message, error)) {
    return false;
  }

  std::vector<base::FilePath> caches;
  for (const std::string& profile : List()) {
    caches.push_back(CacheDirectory(profile));
    if (!cache && EqualsIgnoreCase(profile, identity)) {
      continue;
    }
    const base::FilePath other_cookies = CookiesDirectory(profile);
    if (ContainsPath(resolved, other_cookies) ||
        ContainsPath(other_cookies, resolved)) {
      SetError(error, message);
      return false;
    }
  }
  if (!cache) {
    for (const base::FilePath& cache_directory : caches) {
      if (ContainsPath(resolved, cache_directory) ||
          ContainsPath(cache_directory, resolved)) {
        SetError(error, message);
        return false;
      }
    }
  }
  return true;
}

}  // namespace grancypher
