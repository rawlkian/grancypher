# Grancypher

C++ 重写版。**纯 Win32 + Direct2D 自绘外壳 + 进程内 CEF（chrome 风格）内核。**

```
grancypher/
├─ README.md              本文件
├─ core/                  数据层（C++，与旧版 JSON 逐字兼容，可单测）
│  ├─ app_settings.*          settings.json / bookmarks.json（91 个设置项）
│  ├─ bookmark_store.*        书签树（同级顺序 = 数组下标）
│  ├─ profile_manager.*       账户配置、目录布局、租约锁、旧版迁移
│  ├─ kernel_command_line.*   内核命令行组装（代理 / UA / 图形后端 / feature 合并）
│  └─ url_check.*             代理与书签地址校验（对齐 .NET Uri 语义）
├─ host/                  外壳宿主（Win32 进程，链 libcef.dll）
│  ├─ main.cc                 启动编排 + 窗口过程 + 游戏区适配
│  ├─ shell_renderer.*        Direct2D 绘制 + 布局 + 命中测试
│  ├─ skin.*                  PNG 九宫格皮肤贴图
│  ├─ cef_host.*              CEF 封装（chrome 风格 + SetAsChild）+ 渲染进程注入
│  ├─ devtools_channel.*      进程内 CDP 通道（page 级）
│  ├─ browser_cdp.*           browser 级 CDP（手写 WebSocket，只给扩展加载用）
│  ├─ extension_host.*        扩展加载（工作线程 + 动态端口）
│  ├─ page_script.*           注入到页面的 JS（自动裁切 / 拖拽开关）
│  ├─ page_bridge.*           JS → 宿主的消息通道（CefMessageRouter）
│  ├─ window_state.*          窗口位置尺寸记忆
│  └─ host_log.h              统一日志（[app]/[cef]/[cdp]/[page]/[win]）
├─ webui/                 面板界面（HTML，供设置 / 书签管理等用）
└─ legacy/                已废弃方案留档，不参与构建（见其 README）
```

## 架构要点

**外壳与内核的分工**：外壳负责窗口、边框、标题栏、侧栏、书签栏、快捷键；
内核只负责渲染网页。两者是 Win32 父子窗口关系，中间没有进程边界。

**内核配置**：`CEF_RUNTIME_STYLE_CHROME` + `CefWindowInfo::SetAsChild`。
内容区 inset = 0，所以不需要「顶出去 + 容器裁剪」。**不用 Views 宿主**——
CEF 的 Views API 没有绘制回调，走 Views 就没法自绘贴图边框。

**为什么不自编译 Chromium**：逐条核对旧版 70+ 条功能，必须改内核的 **0 条**。
底层原因是 WebView2 的能力是完整 Chromium 的子集——换内核的价值不在改内核，
而在不再受 WebView2 的限制，旧版那些 monkey-patch 大多可以直接删掉。

**扩展加载**：CEF 156 已移除 CEF 层的扩展 API，Chromium 又移除了
`--load-extension` 开关。唯一路径是 CDP `Extensions.loadUnpacked`，
通过 `CefBrowserHost::ExecuteDevToolsMethod` 在进程内发送，不需要开调试端口。

**页面脚本注入**：CEF 没有 WebView2 的 `AddScriptToExecuteOnDocumentCreated`，
document-start 只能走渲染进程的 `CefRenderProcessHandler::OnContextCreated`。
`window.cefQuery`（`CefMessageRouter`）也必须在渲染进程侧注入。详见
`docs/11-page-script.md`。

## 构建

```bash
bash grancypher/host/build_host.sh          # 编外壳
bash harness/build_and_test.sh              # 编 core 并跑单测
```

依赖：zig（自带 clang + MinGW 头文件 + libc++，**不需要 Visual Studio**）、
一份 CEF 二进制发行包。路径见 `build_host.sh` 顶部的 `CEF_ROOT`。

## 环境变量

| 变量 | 作用 |
| --- | --- |
| `GRANCYPHER_DISABLE_GPU=1` | 软件渲染。无 GPU 的虚拟机必须开，否则 GPU 进程反复崩 |
| `GRANCYPHER_CEF_EMBED=child\|reparent\|alloy` | 嵌入模式，默认 `child`（chrome 风格 + 子窗口）。另两个只作诊断 |
| `GRANCYPHER_CEF_POPUP=window\|child\|default\|cancel` | 网页弹窗策略，默认 `window`（外壳自绘独立窗口）。`child` 收进游戏区，`default` 交给 CEF，`cancel` 直接拦掉，后三者只作诊断对照 |

## 分阶段

| 阶段 | 内容 | 状态 |
| --- | --- | --- |
| **P-1 数据层** | `core/` 五个模块 + 单测 | 已完成 |
| **P0 骨架** | 窗口记忆、自动裁切、配置切换、扩展加载、代理 | 进行中 |
| **P1 核心** | 侧栏、书签栏、快捷键、外观 | 待做 |
| **P2 增强** | 缓存、更新、诊断、分屏、透明度 | 待做 |

功能清单与验收口径见 `docs/01-rewrite-scope.md`。

## 设计尺寸

| 项 | 值 | 来源 |
| --- | --- | --- |
| 窗口圆角 | 13px | `Grancypher_frame.svg` |
| 标题栏高 | 48px | 同上 |
| 左右边框 | 9px | 同上 |
| 底部边框 | 8px | 同上 |
| 侧栏宽 | 34px（可调 28–68） | 旧版 `SidebarWidth` |
| 主色 | `#86cce3` / `#2c9dcd` | 边框渐变 |
| 面板色 | `#f6f2e8` / `#e1e9e8` | 标题栏渐变 |
