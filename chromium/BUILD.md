# Chromium 内核构建

> 目标：产出一个**版本锁定、可复现**的 `Grancypher.Chromium.exe`，供外壳进程启动。
> 本文对应 `docs/02-architecture.md` 的 M0 里程碑。

---

## 0. 先做一件事：别急着自编译

M0 的真实目的是"验证外壳能驱动一个 Chromium"，不是"验证我能编译 Chromium"。

**建议顺序**：

1. 先用 [Chromium 官方快照](https://download-chromium.appspot.com/)（`chrome-win.zip`）跑通外壳嵌入与 CDP 通信 —— 这一步 1 天就能有结果。
2. 外壳能跑了，再花半天到一天配置构建环境。
3. 最后才是自编译。

这样即使构建环境踩坑，也不阻塞整体进度。

---

## 1. 环境要求

| 项 | 要求 |
| --- | --- |
| 系统 | Windows 10 1809+ / 11，x64 |
| CPU / 内存 | 8 核 / 16 GB 起（16 核 / 32 GB 显著更快） |
| 磁盘 | **150 GB 可用**（源码 ~40GB + 中间产物 ~90GB），SSD |
| 编译工具 | Visual Studio 2022（17.x），工作负载 **Desktop development with C++** |
| SDK | Windows 11 SDK **10.0.26100**（版本要匹配 Chromium 要求，见 `build/vs_toolchain.py`） |
| 其他 | depot_tools、Git for Windows、Python 3.11+ |

前置检查：

```bash
# 必须开启长路径支持，否则 gclient sync 会失败
reg query "HKLM\SYSTEM\CurrentControlSet\Control\FileSystem" /v LongPathsEnabled
```

---

## 2. 拉源码

```bash
mkdir D:\chromium && cd D:\chromium

# depot_tools 必须在 PATH 最前面
git clone https://chromium.googlesource.com/chromium/tools/depot_tools.git
export PATH="/d/chromium/depot_tools:$PATH"

fetch --nohooks --no-history chromium
cd src
git fetch --tags
```

### 版本锁定

**这是整个工程最关键的一条纪律**：永远不要用 `main`。

```bash
# 选一个 stable 版本 tag
git checkout refs/tags/140.0.7339.207

gclient sync -D --with_branch_heads --with_tags
gclient runhooks
```

把选定的版本记到 `chromium/VERSION`：

```
chromium=140.0.7339.207
commit=<完整 sha>
synced=2026-10-26
```

---

## 3. 构建参数

`out/Release/args.gn`：

```gn
is_debug = false
is_component_build = false
symbol_level = 0
blink_symbol_level = 0
target_cpu = "x64"
is_official_build = true

# 关掉 PGO：构建时间大约减半，代价是运行性能略降几个百分点
# 验证阶段用 0，正式发版再考虑开启
chrome_pgo_phase = 0

# GBF 有大量音视频资源，需要专有编解码
proprietary_codecs = true
ffmpeg_branding = "Chrome"

enable_widevine = false
dcheck_always_on = false
```

生成并构建：

```bash
gn gen out/Release --args="$(cat ../../chromium/args/release.gn)"
autoninja -C out/Release chrome
```

| 场景 | 耗时（16 核 / 32GB） |
| --- | --- |
| 首次全量 | 2–6 小时 |
| 改一个 .cc 后增量 | 5–30 分钟 |
| 改 args.gn（触发重编） | 接近全量 |

---

## 4. 补丁管理

原则：**patch 数量控制在个位数**，每个 patch 一个目的。

```bash
# 1. 在 src/ 里改代码
cd src
git diff > ../chromium/patches/140/0001-allow-shell-embedding.patch

# 2. 同步上游后重新应用
git apply ../chromium/patches/140/0001-allow-shell-embedding.patch
```

目录约定：

```
chromium/
├─ BUILD.md
├─ VERSION               # 锁定的版本与 commit
├─ args/
│  └─ release.gn         # gn 参数模板
└─ patches/
   └─ 140/               # 按 Chromium 大版本分目录
      ├─ 0001-xxx.patch
      └─ 0002-xxx.patch
```

候选 patch（按优先级，**不一定要做**）：

| 优先级 | patch | 收益 |
| --- | --- | --- |
| P0 | 去掉遥测 / 自动更新 / 首次运行体验 | 减小体积、减少联网 |
| P1 | 无边框窗口 + 客户区几何接口 | 外壳嵌入更稳 |
| P2 | 自定义 zoom 策略 | 替代注入 JS 的缩放 |
| P3 | `URLLoaderFactory` 缓存钩子 | 缓存命中率（见架构 §6） |

---

## 5. 产物

`out/Release/` 下需要随外壳分发的内容：

```
chrome.exe          → 重命名为 Grancypher.Chromium.exe
chrome.dll          （component build 时存在）
*.pak / *.bin       resources.pak、chrome_100_percent.pak 等
locales/            只保留需要的语言，能省 ~30MB
icudtl.dat
v8_context_snapshot.bin
```

建议写一个 `chromium/package.ps1` 做精简 + 重命名 + 打 zip。

---

## 6. 常见坑

| 现象 | 原因 / 处理 |
| --- | --- |
| `gclient sync` 报路径过长 | 未开启 `LongPathsEnabled` |
| `gn gen` 找不到 Windows SDK | VS 里补装 10.0.26100，或改 `vs_toolchain.py` 的版本 |
| `autoninja` 内存爆掉 | 降低并发：`autoninja -j 8 -C out/Release chrome` |
| 链接阶段磁盘不足 | 中间产物极大，预留 150GB 不是保守估计 |
| 增量构建莫名全量 | 改了 `args.gn` 或切换了分支，属正常 |

---

## 7. 与外壳的接口（约定）

外壳启动内核时使用的命令行。**权威实现在 `grancypher/core/kernel_command_line.cc`**，这里只列形状：

```
Grancypher.Chromium.exe
  --user-data-dir=<配置目录>/WebView2/EBWebView
  --disk-cache-dir=<缓存目录>
  --proxy-server=<手动代理>  |  --proxy-pac-url=<PAC>  |  --no-proxy-server
  --use-angle=d3d11|gl
  --user-agent=<按设置覆盖，默认不传>
  --silent-debugger-extension-api
  --load-extension=<太郎目录>
  --remote-debugging-port=0
  --no-first-run --no-default-browser-check --disable-background-mode
  --app=<主页地址>
```

`--remote-debugging-port=0` 会把实际端口写到 `<user-data-dir>/DevToolsActivePort`，外壳读这个文件拿端口，再连 CDP。

从 WebView2 迁过来，三处不能照抄旧版：

1. **`--user-data-dir` 要指到 `WebView2/EBWebView` 这一层。** WebView2 的 user data folder 里真正当 Chromium user-data-dir 用的是再下面一层的 `EBWebView`。指到上一层，Chromium 会另建一套 `Default/`，用户的 Cookie / LocalStorage 全部读不到——升级后要重新登录。
2. **`--allowlisted-extension-id` 删掉。** 那是 WebView2 的白名单：不白名单就不让扩展用 `chrome.debugger`。完整 Chromium 里 `chrome.debugger` 是原生能力，这正是换内核要解放的那部分工作量。
3. **`--disable-features` 只能出现一次。** Chromium 读这个开关只取最后一次出现的值，分两条写会静默覆盖。`SwitchList` 负责合并。

旧版写 `--disk-cache-dir="{path}"` 是带引号的——那对引号是给 WebView2 的字符串解析器看的。真 argv 数组里带引号会变成路径的一部分。
