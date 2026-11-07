# grancypher/core — 数据层

旧版数据的强类型 C++ 模型。**这是"功能 100% 还原"的第一块地基**：能读写旧文件，用户升级才不用重设。

## 文件

| 文件 | 内容 |
| --- | --- |
| `app_settings.h` | 11 个枚举、9 个嵌套结构、`AppSettings`（91 个设置项） |
| `app_settings.cc` | `LoadSettings` / `SaveSettings` / `LoadBookmarks` / `SaveBookmarks` |
| `profile_manager.h` | 账户配置：目录布局、位置注册表、租约锁、旧版迁移 |
| `profile_manager.cc` | 上述实现（对应旧版 `ProfileService.cs`） |
| `kernel_command_line.h` | 内核命令行组装（对应旧版 `BrowserEnvironmentService` + `BrowserUserAgentService`） |
| `bookmark_store.h` | 书签树：同级顺序、拖动重排、级联删除、数据体检 |
| `url_check.h` | 代理与书签地址校验（对齐 .NET `Uri` 语义，不用 `GURL`） |
| `*_unittest.cc` | 磁盘契约与行为契约测试，`grancypher_unittests` 可执行文件 |

## 三条硬约束

### 1. JSON 键名必须与旧版逐字一致

旧版是 C# `System.Text.Json`，**默认不改大小写**，所以键名是 PascalCase：

```json
{ "MuteGameWindows": false, "SidebarWidth": 34, "ProxyMode": "Pac" }
```

C++ 成员用 `snake_case`，映射靠 X-macro 的第二列。改键名 = 用户配置全丢。

### 2. 枚举是字符串，不是数字

`"Pac"` / `"Light"` / `"SimplifiedChinese"`。**枚举声明顺序也不能变**——旧版注释明确写了"保留既有数值"，说明早期版本可能存过数字。

### 3. 未知键必须原样保留

旧版用 `[JsonExtensionData]` 把不认识的键收进 `AdditionalSettings`，写回时再吐出来。新版必须照做，否则：

- 用户从新版降级回旧版 → 新版的键全丢
- 旧版未来加字段 → 新版一保存就被清空

实现见 `LoadSettings` 末尾的 `known` 集合 + `unknown_fields`。

## 为什么用 X-macro

91 个字段，手抄「结构体声明 / 读取 / 写入」三处，漏一个就是静默丢配置。X-macro 让三处从**同一份列表**展开：

```cpp
#define GC_SETTINGS_SCALARS(F) \
  F(Bool, MuteGameWindows, mute_game_windows, false) \
  F(Int,  SidebarWidth,    sidebar_width,    34) \
  ...
```

```cpp
// 结构体
#define GC_DECLARE_SCALAR(tag, key, member, def) GC_TYPE_##tag member = def;
// 读取
#define GC_LOAD_SCALAR(tag, key, member, def) Read##tag(d, #key, &s.member);
// 写入
#define GC_SAVE_SCALAR(tag, key, member, def) out.Set(#key, s.member);
```

加字段只改一处。

## 用法

```cpp
#include "grancypher/core/app_settings.h"

std::string error;
auto settings = grancypher::LoadSettings(profile_dir.AppendASCII("settings.json"), &error);
if (!settings) {
  LOG(ERROR) << "加载配置失败：" << error;
  settings = grancypher::AppSettings();  // 回落默认值
}

// 改完写回
grancypher::SaveSettings(path, *settings, &error);
```

## 书签的双来源

旧版 0.3.5 之前书签存在 `settings.json` 的 `Bookmarks` 数组里，之后拆到独立的 `bookmarks.json`。

**加载顺序**：先试 `bookmarks.json`，不存在再读 `settings.json` 里的 `Bookmarks`（兼容老用户）。

## 账户配置的磁盘契约

旧版把「身份」「显示名」「物理目录」拆成三件事，新版照抄——这是账户列表不丢的前提：

| 概念 | 说明 |
| --- | --- |
| identity | 目录名 / 租约名。默认是 `Default`，用户新建的是 `Account_<guid:N>`，**永不改变** |
| display | 界面显示名，存在 `*.location.json` 里，随时可改 |
| directory | 物理目录，默认 `<data>/Profiles/<identity>`，可被用户搬走 |

```
<data>/Profiles/<identity>/settings.json          配置正文
<data>/Profiles/<identity>/bookmarks.json         书签
<data>/Profiles/<identity>.location.json          位置注册表
<data>/startup-profile.json                       {"Profile":"<identity>"}
<data>/.profile-locks/<identity>.lock             实例租约
<program>/settings.json                           0.4 之前的旧布局
```

`<data>` = `%LOCALAPPDATA%\Grancypher`，`<program>` = exe 所在目录。

两个容易踩的点：

1. **`location.json` 的枚举是数字，不是字符串。** 旧版这个序列化器没挂 `JsonStringEnumConverter`（和 `settings.json` 不一样），所以是 `"PendingMode": 0`。
2. **`--profile` 传不认识的名字不报错。** 旧版会把它原样返回，指向一个还没创建的配置。只有名字本身非法（空/超长/含控制字符）才回落。

## 租约（多开与删除的保护）

同一配置允许多个实例同时持有**共享**租约；删除/搬迁前要拿**独占**租约，拿不到就说明有实例在跑。

POSIX 用 `fcntl` 的读写锁，天然支持。Windows 的 `LockFile` 只有独占语义，所以：共享租约锁一个随机字节、独占租约锁 `[0, 2GB)`——独占必然与任何共享重叠，共享之间互不重叠。

## 内核命令行

外壳与内核之间只有两样硬契约：命令行开关、CDP。`kernel_command_line.{h,cc}` 是前者。

从 WebView2 换到自编译 Chromium，三处不能照抄：

1. **`--user-data-dir` 要指到 `WebView2/EBWebView`。** WebView2 的 user data folder 里真正当 Chromium user-data-dir 用的是再下面一层。指到上一层，Chromium 会另建 `Default/`，Cookie / LocalStorage 全读不到——升级后要重新登录。
2. **`--allowlisted-extension-id` 删掉。** 那是 WebView2 的白名单，完整 Chromium 里 `chrome.debugger` 是原生能力。
3. **`--disable-features` 只能出现一次。** Chromium 只取最后一次的值，分两条写会静默覆盖，所以由 `SwitchList` 合并。

还有一处更隐蔽的：旧版写 `--disk-cache-dir="{path}"` 是带引号的，那对引号是给 WebView2 的字符串解析器看的；真 argv 数组里带引号会变成路径的一部分。

代理串校验没有用 `GURL`——`.NET Uri` 对 `socks5://` 这类非标准 scheme 也能解析出 Host，而 `GURL` 会把整串塞进 `path`、`host()` 为空，照它写会把用户的 SOCKS 代理判成非法。

## 书签树：同级顺序在数组里，不在字段里

旧版 `Bookmark` **没有 `Order` 字段**。同级顺序完全由「在 `settings.json` 的 `Bookmarks` 数组里的先后」决定，渲染时过滤：

```csharp
Bookmarks.Where(x => x.ParentId == parentId)
```

所以在 JSON 里**看不出任何排序信息**——数组顺序就是唯一信号。这带来两条纪律：

1. 任何时候都不要对书签排序，`ChildrenOf` 必须按列表顺序返回。
2. 「拖动重排」= 在数组里挪位置，不要引入第二个顺序来源。

搞错的表现是「拖了没反应」或者「重启后顺序乱跳」，而且改坏之后旧版读出来也是乱的。

另外两条容易漏的旧版行为，也照抄了：

- **拖进文件夹时会把 `ShowInSidebar` 置 false。** 文件夹里的东西不占侧栏位置。
- **编辑时改父级不动列表位置。** 旧版 `Save` 只改 `ParentId`，于是该项在数组里原地不动，在新父级下排到它原本的相对位置——可能排在已有子项前面。

## 单测

```bash
# 树内
autoninja -C out/Default grancypher_unittests
out/Default/grancypher_unittests
```

测的是**磁盘契约**，不是实现细节：旧布局能不能认出来、`location.json` 的字段名与 null、`--profile` 的解析优先级、迁移幂等性。

## 待补

- [ ] 用真实旧版 `settings.json` 做一次逐字段比对（脱敏后作为 fixture）
- [ ] F 模块（用户配置管理）时的搬迁与删除：`ScheduleRelocation` / `TryCompletePendingRelocation` / `ScheduleCacheCopy` / `EnsureCoLocatedCookies` / `Delete`。这些全是**删除或搬移用户数据**的路径，安全校验一条都不能省，所以没在数据层顺手写掉
- [ ] `List()` 目前每次都扫盘。配置多了要加缓存 + 变更失效

## 状态

代码已写，**尚未在 Chromium 树内编译验证**。首次编译大概率要处理 `base::Value` API 的版本差异（本项目按 M140 系列编写）。
