## Windows 验证入口（2026-10-30）

在 PowerShell 中运行 `./harness/build_and_test.ps1`。入口自动查找 Git Bash，
编译器按 `ZIG` 环境变量、PATH、Python `ziglang` 包、旧机器默认路径的顺序查找。
也可用 `-Zig C:/path/to/zig.exe -Bash C:/path/to/bash.exe` 明确指定。
安装编译器：`python -m pip install ziglang`。

当前源码已使用 MinGW 13.1 重新编译：**199 tests, 0 failed**（含五条宿主日志与五条网卡速率格式测试）。
未找到 zig 时会回退到 `D:/Qt/Tools/mingw1310_64/bin/g++.exe`；也可通过 `CXX` 指定编译器。
下方早期统计为历史记录。

# harness — 树外编译验证

在没有 Chromium 源码、没有 Visual Studio 的机器上，把 `grancypher/core` 的
模块和宿主的纯逻辑（`game_fit_math`、日志、网卡速率格式）**真实编译并运行**一遍。

```bash
bash harness/build_and_test.sh          # 编译 + 运行
bash harness/build_and_test.sh --clean  # 清掉产物
```

产物落在 `harness/out/`（已 gitignore）。编译日志在 `harness/out/build.log`。

## 当前结果

```
[==========] 199 tests ran, 0 failed, 0 assertions failed
```

编译 0 warning（开了 `-Wall -Wextra`）。分布：

| 套件 | 条数 | 覆盖 |
| --- | --- | --- |
| `ProfileManagerTest` | 40 | 配置发现、`location.json` 形状、迁移、Windows 租约 |
| `BookmarkStoreTest` | 29 | 树操作、顺序、环数据、级联删除、三种落点 |
| `AppSettingsTest` | 31 | 设置项、未知键保留、枚举降级、坏 JSON、旧直连迁移 |
| `KernelCommandLineTest` | 16 | 开关合并、代理三模式、UA、路径不加引号 |
| `UpdatePackageTest` | 15 | 包校验、路径逃逸、进度与错误分支 |
| `UserScriptAssetsTest` | 14 | 地址/integrity、本地与远端、限额、缓存 |
| `UpdateCheckTest` | 12 | 版本解析、跳过版本、连接失败 |
| `LocalizationTest` | 11 | 四语言键完整性与回退 |
| `GameFitMathTest` | 9 | 两栏差值求和、扩展死区、目标钳制、分屏宽度 |
| `EnvironmentReportTest` | 6 | 报告字段与脱敏 |
| `HostLogTest` | 5 | `Logs/app-*.log`、debug 标记、PID/时间 |
| `NetworkConfigTest` | 5 | 网卡速率文本（Gbps/Mbps/Kbps、三位小数、0 未知） |
| `CacheInfoTest` | 4 | 缓存子目录统计与清理 |
| `SwitchListTest` | 3 | `--disable-features` 只能出现一次 |
| `KernelPathsTest` | 1 | `--user-data-dir` 指到 `EBWebView` |
| `BookmarkUrlTest` | 1 | 书签 URL 校验 |

## 它到底验证了什么

| 能验证 | 不能验证 |
| --- | --- |
| C++ 语法、类型、模板实例化 | 与真实 Chromium `base` 的 API 吻合度 |
| `core` 五个模块自身的逻辑 | GN / BUILD.gn 的正确性 |
| 磁盘契约（settings.json / location.json / bookmarks.json） | 与真实内核的进程外嵌入 |
| Windows 租约锁的互斥行为 | 跨平台（POSIX 分支在这里根本不编译） |
| JSON 读写与旧版格式的兼容 | 性能与内存行为 |

**最重要的一句**：这份验证证明"代码是自洽的"，**不证明**"代码在真实
Chromium 树里能编过"。后者的唯一证明方式是进树构建。

## 工具链

用的是 `zig c++`——zig 自带 clang 前端 + MinGW-w64 头文件 + libc++，
`-target x86_64-windows-gnu` 不需要任何 Windows SDK。装法是
`pip install ziglang`（PyPI 上有打包好的编译器二进制，国内镜像很快）。

默认路径 `D:/tmp/gc-build/zigpkg/ziglang/zig.exe`，可用环境变量覆盖：

```bash
ZIG=/path/to/zig bash harness/build_and_test.sh
```

首次编译会花 10 分钟左右构建 sysroot 缓存，之后每次 30 秒到几分钟。

## 垫片（`harness/shim/`）

`grancypher/core` 只依赖 `base` 的一小部分，垫片按需实现了这些：

```
build/build_config.h              IS_WIN=1、BUILDFLAG、FILE_PATH_LITERAL
base/files/file_path.h            FilePath（StringType = std::wstring）
base/files/file.h                 File + GetPlatformFile() → 真 HANDLE
base/files/file_util.h            PathExists / ReadFileToString / WriteFile / Move …
base/files/file_enumerator.h      FILES / DIRECTORIES + 通配符
base/files/scoped_temp_dir.h      临时目录
base/values.h                     Value / Value::Dict / Value::List
base/json/json_reader.h           RFC 8259 递归下降解析器
base/json/json_writer.h           序列化（含 pretty print）
base/path_service.h               DIR_CURRENT / DIR_EXE / DIR_LOCAL_APP_DATA
base/uuid.h                       Uuid::GenerateRandomV4
base/rand_util.h                  RandInt / RandUint64
base/strings/string_util.h        TrimWhitespaceASCII
base/i18n/char_iterator.h         UTF8CharIterator（逐码点）
base/containers/flat_set.h        std::set 顶上
base/logging.h                    只求存在
unicode/uchar.h                   u_isalnum / u_iscntrl（按区段近似）
testing/gtest/include/gtest/gtest.h  极简 gtest（9 个宏）
```

垫片里凡是"可能有争议"的地方都写了注释说明为什么这么选，尤其是：

* **`Move` 必须带 `MOVEFILE_REPLACE_EXISTING`**。已核对
  `base/files/file_util_win.cc` 的真实实现——少了它，"写临时文件再改名
  覆盖"在目标已存在时会失败，而 `profile_manager` 的原子写入正是这个模式。
* **Dict 按键排序**。`base::Value::Dict` 是 `std::map`，序列化输出天然有序。
  垫片照抄，否则"未知键原样保留"的测试会得到不同结果。
* **INT 与 DOUBLE 严格区分**。`FindInt` 只认 INT，`FindDouble` 只认 DOUBLE。
  `app_settings` 的 `ReadInt` 靠这个差异做降级，垫片一宽松就测不出真问题。
* **浮点最短往返表示**。`3.0` 序列化成 `3`——这是 Chromium 的真实怪癖
  （`NumberToString` 不补 `.0`），不是垫片的 bug。

### 已知垫片与真实实现的差异

1. `unicode/uchar.h` 的 `u_isalnum` 按 Unicode 区段近似，不是完整字符数据库。
   生僻字/符号区的判断可能与真 ICU 不同。
2. `Value` 没有 64 位整型，没有内存估算，越界/类型不符时返回中性值而不是
   `CHECK` 崩溃。
3. gtest 垫片的 `EXPECT_EQ` 会把两侧按值拷贝，不能比较不可拷贝类型。
4. `JSONWriter` 的 pretty print 用 3 空格缩进（真实值未逐字节核对，但
   `core` 的测试只按子串检查，不影响结论）。

## 目录

```
harness/
  build_and_test.sh     一条命令编译 + 运行
  shim/                 上面那些垫片
  out/                  产物与日志（gitignore）
```

## 这一轮验证抓到的真问题

记录在这里，因为它们是"编译验证值得做"的证据：

1. **`std::vector<UserScriptRequire> requires;` 编不过** —— `requires` 是
   C++20 保留关键字。已改名为 `require_entries`，磁盘上的 JSON 键仍是
   `"Requires"`。
2. **`::LockFile` 传了 6 个参数** —— `LockFile` 只有 5 个参数、不支持
   `OVERLAPPED`，而且**会阻塞**。原代码的意图是"拿不到锁就立刻报占用"，
   用 `LockFile` 会让第二个实例永久挂死在启动阶段。已改成
   `LockFileEx` + `LOCKFILE_FAIL_IMMEDIATELY`，解锁改用 `UnlockFileEx`
   （区间起点必须从 `OVERLAPPED.Offset` 回填）。
3. **`grancypher/core/...` 的 include 路径对不上目录** —— 目录原本叫
   `shell/`，与 include 里的 `grancypher/` 前缀不一致。已把 `shell/`
   重命名为 `grancypher/`，与将来进 Chromium 树的位置一致。

以及三条**测试期望写错**（代码是对的）：

4. `MissingFieldsUseDefaults` 把 `WindowHeight` 的默认值写成 850，实际是
   1100（850 是 `WindowWidth`）。已对照旧版 `AppSettings.cs` 修正。
5. `PointsAtWebView2InnerDirectory` 用正斜杠构造路径，却期望结果也是正斜杠。
   `FilePath::Append` 补的是**平台分隔符** `\`，所以真实结果是混合分隔符。
   已改用反斜杠输入（生产环境里路径来自 `%LOCALAPPDATA%`，本来就是反斜杠）。
6. `EmitsDataDirectorySwitchesWithoutQuotes` 同上。



## Qt/CEF 构建与回归（当前机器）

已安装 `D:/Qt/6.8.3/mingw_64`、`D:/Qt/Tools/mingw1310_64`，
SDK 在 `D:/GrancypherToolchain/cef_binary_156.0.14+g4fa4ab5+chromium-156.0.8078.48_windows64_minimal`。
Git Bash 中运行：

```bash
bash grancypher/host/build_cef_wrapper_mingw.sh
bash grancypher/host/build_qt.sh
python harness/tools/probe_split_promotion.py
python harness/tools/probe_dual_pane_fit.py
python harness/tools/probe_splitter_drag.py
python harness/tools/probe_logs.py
python harness/tools/probe_cef_proxy.py
python harness/tools/probe_cef_user_agent.py
python harness/tools/probe_managed_cache.py
python harness/tools/probe_cache_directory.py
python harness/tools/probe_native_bookmarks.py
python harness/tools/probe_extension_window_model.py
python harness/tools/probe_update_setup_branch.py
python harness/tools/probe_settings_buttons.py
python harness/tools/probe_popup_hover_bubble.py --surface popup
python harness/tools/probe_popup_hover_bubble.py --surface panel
```

wrapper、Qt 外壳完整构建及上述回归均通过。`probe_dual_pane_fit.py` 用本机
HTTPS 假游戏页（`--host-resolver-rules` 把 `game.granbluefantasy.jp` 指到
127.0.0.1）验证双视图自适应：两栏各报 `内容 481 / 视口 428`，窗口按两栏差值
之和从 900 增到 1006，分隔条落到 `481/481`，CEF 子窗口按 DPI 缩放实测为
`722/722`。`probe_splitter_drag.py` 在同一套双视图环境里向宿主窗口投递鼠标
消息拖分隔条 120 DIP，断言两栏宽度按同一像素数此消彼长、总宽不变且不被
自动适配弹回。`probe_logs.py` 验证按配置的
`Logs/app-yyyyMMdd.log`、`Logs/debug.log` 和菜单 Debug 模式跨重启；
`probe_cef_proxy.py` 用回环代理验证手动 / PAC 链路确实经过 CEF，
`probe_cef_user_agent.py` 用 CDP 读取 `navigator.userAgent` 验证三种 UA 模式；
`probe_managed_cache.py` 在本机 443 起回环 HTTPS，把游戏 / CDN 域名映射到
127.0.0.1，加载带版本号的 JS / PNG 两次，验证托管缓存首次落盘、二次命中，
并检查关机后的 `cache-host-stats.json`。`probe_cache_directory.py` 验证 E5
缓存目录：自定义 `CacheDirectory` 同时接管 `--disk-cache-dir` 与
`ManagedResources`，`--migrate-data --wait-for-pid` 完成复制 / 改写设置 /
清空 pending，迁移后的启动把新目录传给内核（可用 `--binary` 指定任一已构建外壳）。
`probe_native_bookmarks.py`
验证 F8 扩展书签：宿主把 `bookmarks.json` 写成 `<profile>/Default/Bookmarks`
原生镜像后，加载 `harness/probe_extension`，断言扩展 service worker 的
`chrome.bookmarks.getTree` / `search` / `get` 能读到层级、顺序、URL 与中文标题。
`probe_extension_window_model.py` 在同一套环境里断言 `chrome.tabs.query`、
`windows.getAll`、`windows.getCurrent` 都返回真实对象（CHROME runtime），
而不是 alloy 时代的空数组。`probe_update_setup_branch.py` 临时放置
`unins000.exe` 让宿主走安装版更新：本地 HTTP 提供 stub Setup，断言静默参数、
`/DIR` 指向含空格的沙盒、安装后主程序哈希变化、退出码 0，并以原 profile 重启；
stub 与临时标记都在 `finally` 清理。
`probe_settings_buttons.py` 用 `GRANCYPHER_DUMP_SETTINGS` 读取设置窗口控件
几何，向窗口投递鼠标消息操作不透明度滑杆与底部按钮，按 apply-only 语义验证：
拖动滑杆不写 `settings.json`，取消既不落盘也不改已经生效的窗口透明度；
应用落盘但不关窗，透明度就地生效，之后再取消仍停在已应用值；
确定应用并关窗。三处都只跑在临时 LOCALAPPDATA 上，结束后按临时目录名
清理 CEF 辅助进程。
`probe_popup_hover_bubble.py` 用自带的 fixture 扩展（临时目录，`--surface
popup|panel`）验证两件事：内核报的 popup 内容尺寸和窗口的 DIP 尺寸一致（「太宽」
是扩展自己的 CSS，不是外壳加的数），以及悬停链接时**不出现**内核的链接地址气泡。
那气泡是内核浏览器 UI 建的独立顶层窗口（`Chrome_WidgetWin_1`，扩展样式
`LAYERED|TOOLWINDOW|NOACTIVATE`，贴在内容窗口左下角、按 URL 变宽），外壳给扩展
辅助浏览器传 `CefBrowserSettings::chrome_status_bubble = STATE_DISABLED` 关掉它，
探针断言日志里有「辅助浏览器状态气泡已关闭: chrome-extension://…」，再按
「hover 前后的可见窗口清单 diff」确认没有贴左下角的小顶层窗口。链接悬停落地用
fixture 的 `a:hover` 纯红像素断言，避免「没悬停上」被当成「没气泡」。侧栏是主窗口
里的子窗口，主窗口在自动化里不是前台，探针靠外壳的 `GRANCYPHER_FOCUS_MAIN=<ms>`
调试钩子把它拉到前台，悬停才能到达内核。
回归使用临时 LOCALAPPDATA，不会修改实际账户；测试输出会给出日志目录。

**探针不得按镜像名杀进程。** 外壳改名成 `grancypher_qt.exe` 之后，正式构建和发行包
里的产物是同一个镜像名，`taskkill /IM` 会连用户正在玩的那一份一起干掉。归属由
`probe_embed.owned_pids()` 判定：只有可执行文件在 `harness/out`（或显式传入的
`extra_dirs`）里的进程才算探针自己的；`kill_all()` 收尾会打印
`跳过 N 个非探针外壳进程`，好让「没清干净」和「清错了」仍能区分。截图同理，
`print_window.py --proc` 要配 `--pid`，否则面积最大的那个窗口是用户的。
只起 Win32 老外壳的探针（`probe_cdp` / `probe_extension` / `probe_surface`）默认仍
指向 `grancypher_host.exe` 并在入口断言它存在——固定 9222 端口和
`GRANCYPHER_CEF_EMBED` 都是 Qt 外壳不认的行为，起一个连不上的现代窗口只会浪费时间。

真实游戏渲染仍需验收（当前日志有 GPU 回退）。
