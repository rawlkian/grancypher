// Copyright 2026 Grancypher. All rights reserved.
//
// 账户配置（profile）管理：目录布局、位置注册表、租约锁、旧版迁移。
//
// 对应旧版 Services/ProfileService.cs（746 行）。旧版把「配置身份」「显示名」
// 「物理目录」三件事拆开了，这是理解本文件的前提：
//
//   identity  目录名 / 租约名 / 锁文件名，一旦生成永不改变。
//             默认配置固定为 "Default"；用户新建的是 "Account_<guid:N>"。
//   display   界面上显示的名字，存在 <profile>.location.json 里，随时可改。
//   directory 物理目录，默认 <data>/Profiles/<identity>，可被用户搬到别处。
//
// 磁盘契约（必须逐字兼容，否则用户升级后账户列表清空）：
//
//   <data>/Profiles/<identity>/settings.json         配置正文
//   <data>/Profiles/<identity>/bookmarks.json        书签
//   <data>/Profiles/<identity>/WebView2/             内嵌 Cookies（共址模式）
//   <data>/Profiles/<identity>.location.json         位置注册表（见 ProfileLocation）
//   <data>/startup-profile.json                      {"Profile":"<identity>"}
//   <data>/.profile-locks/startup-profile.lock       注册表写锁
//   <data>/.profile-locks/<identity>.lock            实例租约
//   <program>/settings.json                          0.4 之前的旧布局（Default）
//   <program>/settings.<identity>.json               0.4 之前的旧布局（其他）
//
// 注意 <data> 与 <program> 是两个不同的根：
//   data     = %LOCALAPPDATA%\Grancypher（用户数据，可漫游/备份）
//   program  = exe 所在目录（旧版把配置写在安装目录里，迁移时要从这里捞）

#ifndef GRANCYPHER_CORE_PROFILE_MANAGER_H_
#define GRANCYPHER_CORE_PROFILE_MANAGER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "grancypher/core/app_settings.h"

namespace grancypher {

// 对应旧版 ProfileRelocationMode。顺序即序列化值，不要调整。
enum class ProfileRelocationMode { kMove, kNew, kExisting };

// 对应旧版 ProfileService.ProfileLocation。
//
// 序列化格式有两个坑，都是 System.Text.Json 的默认行为，必须照抄：
//   1. 属性名 PascalCase，且**七个键全写**（null 也写 null）。
//   2. 枚举按**数字**写（旧版这个序列化器没挂 JsonStringEnumConverter，
//      和 settings.json 的处理不一样）。所以是 "PendingMode":0 而不是 "Move"。
struct ProfileLocation {
  std::optional<std::string> directory;            // Directory
  std::optional<std::string> display_name;         // DisplayName
  std::optional<std::string> pending_directory;    // PendingDirectory
  ProfileRelocationMode pending_mode = ProfileRelocationMode::kMove;
  bool cookies_co_located = false;                 // CookiesCoLocated
  std::optional<std::string> pending_cache_source;  // PendingCacheSource
  std::optional<std::string> pending_cache_target;  // PendingCacheTarget
};

// 实例租约。旧版用 FileStream 的 FileShare 语义：
//   共享租约（FileShare.ReadWrite）—— 同一配置可被多个实例同时持有；
//   独占租约（FileShare.None）—— 用于「确认没有实例在跑」。
//
// C++ 侧跨平台实现见 .cc：POSIX 用 fcntl 的读写锁天然支持；Windows 的
// LockFile 只有独占语义，所以共享租约锁「一个随机字节」、独占租约锁
// 整个区间——独占必然与任何共享租约重叠，共享之间互不重叠。
class ProfileLease {
 public:
  ProfileLease() = delete;
  ~ProfileLease();
  ProfileLease(const ProfileLease&) = delete;
  ProfileLease& operator=(const ProfileLease&) = delete;

  bool is_exclusive() const { return exclusive_; }
  bool is_valid() const { return file_.IsValid(); }

 private:
  friend class ProfileManager;
  ProfileLease(base::File file, bool exclusive, uint32_t lock_offset);

  base::File file_;
  bool exclusive_ = false;
  // 共享租约在 Windows 上锁的字节偏移；POSIX 不使用。
  uint32_t lock_offset_ = 0;
};

class ProfileManager {
 public:
  static constexpr char kDefaultProfile[] = "Default";
  // 旧版硬编码的上限：1–48 个字符。
  static constexpr size_t kMaxNameLength = 48;

  // |data_directory| 用户数据根；|program_directory| 旧版配置所在的安装目录。
  // 两个都可注入，便于单测。
  ProfileManager(base::FilePath data_directory, base::FilePath program_directory);
  ~ProfileManager();

  ProfileManager(const ProfileManager&) = delete;
  ProfileManager& operator=(const ProfileManager&) = delete;

  // %LOCALAPPDATA%\Grancypher（其他平台按 base::DIR_LOCAL_APP_DATA 折算）。
  static base::FilePath DefaultDataDirectory();
  // exe 所在目录，即旧版的 AppContext.BaseDirectory。
  static base::FilePath DefaultProgramDirectory();

  const base::FilePath& data_directory() const { return data_directory_; }
  const base::FilePath& program_directory() const { return program_directory_; }
  base::FilePath ProfileRoot() const;

  // ---- 名称校验与解析 ----
  // 1–48 个字母/数字/汉字/短横线/下划线，且不是 Windows 保留设备名。
  static bool IsValidName(const std::string& name);
  // 显示名只要求 1–48 字符、无控制字符。成功时写入 |normalized|（已 trim）。
  static bool IsValidDisplayName(const std::string& display_name,
                                 std::string* normalized);

  // 大小写不敏感地把 |name| 归一到已有身份上；没有匹配则原样返回。
  // 名称非法时返回空并写 |error|。
  std::string ResolveName(const std::string& name, std::string* error) const;

  // ---- 枚举 ----
  // Default 永远排第一，其余按身份名的大小写不敏感序。
  std::vector<std::string> List() const;
  std::vector<std::string> ListInDisplayOrder() const;
  bool MoveInDisplayOrder(const std::string& identity,
                          bool up,
                          std::string* error);

  // ---- 路径 ----
  base::FilePath ProfileDirectory(const std::string& name) const;
  // 优先 <profile>/settings.json；不存在时回落到旧版的 <program>/settings*.json。
  base::FilePath SettingsPath(const std::string& name) const;
  base::FilePath LegacySettingsPath(const std::string& name) const;
  base::FilePath LocationPath(const std::string& name) const;
  base::FilePath CookiesDirectory(const std::string& name) const;
  base::FilePath CacheDirectory(const std::string& name) const;

  // ---- 位置注册表 ----
  ProfileLocation ReadLocation(const std::string& name) const;
  bool WriteLocation(const std::string& name, const ProfileLocation& location);
  std::optional<std::string> DisplayName(const std::string& name) const;

  // ---- 启动配置 ----
  // 读取 startup-profile.json；文件缺失/损坏/指向不存在的配置时回落 Default。
  std::string StartupProfileName() const;
  bool SetStartupProfile(const std::string& name, std::string* error);
  // 扫描命令行里的 "--profile <name>"。
  // 注意旧版对**不认识**的名字不报错——原样返回，指向一个还没创建的配置。
  // 只有名字本身非法（空/超长/含控制字符）或显示名撞车时才置 *|error|，
  // 并回落到 StartupProfileName()（旧版 ReadProfileName 就是这个行为）。
  std::string ResolveStartupProfile(const std::vector<std::string>& arguments,
                                    std::string* error) const;
  // 显示名 → 身份。同名多义时报错，要求用户改用固定标识。
  std::string ResolveProfileArgument(const std::string& name,
                                     std::string* error) const;

  // ---- 租约 ----
  std::unique_ptr<ProfileLease> AcquireLease(const std::string& name,
                                             bool exclusive,
                                             std::string* error) const;
  bool IsInUse(const std::string& name) const;

  // ---- 迁移与增改 ----
  // 把旧版 <program>/settings*.json 搬到 <data>/Profiles/<id>/settings.json。
  // 已存在目标时什么都不做（幂等）。
  bool MigrateLegacyProfile(const std::string& name, std::string* error);
  bool Create(const std::string& name, AppLanguage language, std::string* error);
  // 生成 "Account_<guid:N>" 身份并挂上显示名，返回身份。
  std::optional<std::string> CreateNamedProfile(const std::string& display_name,
                                                AppLanguage language,
                                                std::string* error);
  bool Rename(const std::string& name,
              const std::string& display_name,
              std::string* error);

  // 是否与其他配置共用缓存目录。
  bool IsCacheShared(const std::string& name) const;

  // ---- 目录迁移（E5）----
  //
  // 对应旧版 ScheduleRelocation / TryCompletePendingRelocation。迁移分两步：
  //   1. ScheduleRelocation 只写位置注册表（PendingDirectory + PendingMode），
  //      不动任何用户数据；
  //   2. 下一次启动（或 --migrate-data 辅助进程）调用
  //      TryCompletePendingRelocation 真正复制/切换。
  //
  // 这样正在运行的实例可以继续用旧目录，直到它退出为止——旧版也是这个
  // 时序（租约失败时迁移顺延）。
  //
  // 三种模式：
  //   Move     把当前配置（以及独立存放的 Cookies）复制到新目录，删掉旧目录；
  //   New      在空目录里生成一份全新的空配置（不带走登录状态）；
  //   Existing 接管新目录里已有的配置，不复制、不删除任何东西。
  bool ScheduleRelocation(const std::string& name,
                          const base::FilePath& selected_directory,
                          ProfileRelocationMode mode,
                          std::string* error);
  std::optional<std::string> PendingRelocation(const std::string& name) const;
  std::optional<ProfileRelocationMode> PendingRelocationMode(
      const std::string& name) const;
  // 有未完成迁移且成功完成时返回 true。没有待办或租约被占用时返回 false
  // （后者会写 |error|，调用方应在下次启动重试）。
  bool TryCompletePendingRelocation(const std::string& name,
                                    std::string* error);

  // ---- 删除（E1）----
  //
  // 对应旧版 ProfileService.Delete。默认配置、当前默认启动配置、正在被实例
  // 持有的配置都拒绝删除；删之前三重校验（配置目录 / Cookies / 可选缓存），
  // 任何一项不安全都整体中止。|delete_cache| 只在缓存未被其他配置共用时生效。
  bool Delete(const std::string& name, bool delete_cache, std::string* error);

  // ---- 缓存目录搬移（E5）----
  //
  // 对应旧版 ScheduleCacheCopy / CancelCacheCopy / TryCompletePendingCacheCopy。
  // 和配置目录迁移一样分两步：Schedule 只在 .location.json 里记下源/目标，
  // 真正复制由下一次启动（或 --migrate-data 辅助进程）完成，避免正在运行的
  // 实例还在往旧目录写。
  //
  // |source| 通常是当前生效的缓存目录；|target| 是设置页里新选的目录。
  bool ScheduleCacheCopy(const std::string& name,
                         const base::FilePath& source,
                         const base::FilePath& target,
                         std::string* error);
  void CancelCacheCopy(const std::string& name);
  // 有未完成搬移且成功完成时返回 true。没有待办返回 false 且不写 |error|；
  // 租约/共享缓存/复制失败时返回 false 并写 |error|，调用方应下次启动重试。
  bool TryCompletePendingCacheCopy(const std::string& name,
                                   std::string* error);

  // 旧版 EnsureCoLocatedCookies 有意不实现：CEF 的 Cookies 本来就在配置目录
  // 里，WebView2 子目录不再是活动数据，没有需要归位的独立 Cookies 目录。

 private:
  bool EnsureUniqueDisplayName(const std::string& display_name,
                               const std::optional<std::string>& except,
                               std::string* error) const;
  bool MatchesDisplayName(const std::string& identity,
                          const std::string& name) const;
  bool CreateCore(const std::string& identity,
                  AppLanguage language,
                  std::string* error);
  bool RenameCore(const std::string& identity,
                  const std::string& display_name,
                  std::string* error);
  // 共享/独占注册表写锁，等价旧版 AcquireStartupLease()。
  std::unique_ptr<ProfileLease> AcquireStartupLease(std::string* error) const;
  // 删除配置目录前的安全校验：只允许 Profiles 根下的直接子目录，或用户
  // 显式登记过的外部目录；含链接、或包含其他账户的 Cookies/缓存时拒绝。
  bool ValidateProfileFolderDeletion(const std::string& identity,
                                     const base::FilePath& target,
                                     bool delete_cache,
                                     std::string* error) const;
  // 删除 Cookies / 缓存目录前的安全校验：不能是盘符根、程序目录、数据目录、
  // 用户目录、系统目录，不能包含配置目录，不能与其他账户的资料重叠。
  bool ValidateDataDeletion(const std::string& identity,
                            const base::FilePath& target,
                            bool cache,
                            std::string* error) const;

  base::FilePath data_directory_;
  base::FilePath program_directory_;
};

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_PROFILE_MANAGER_H_
