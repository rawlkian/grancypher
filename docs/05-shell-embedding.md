# 05 · 外壳嵌入内核（进程外嵌入）

> **已被 06 取代（2026-10-27）。** 本文记录的是「外壳 + 外部 `chrome.exe --app`
> 进程外嵌入」阶段的结论。内核换成**进程内 CEF** 之后：
>
> * 「顶出去 + 容器裁剪 + 运行时测 inset」那一整套**完全不需要**——CEF 用
>   `SetAsChild` 建出来的子窗口 inset 就是 0，没有内核自绘的标题栏；
> * `kernel_content_inset.cc` / `window_embed.cc` 已退出构建；
> * 现行方案见 `06-cef-runtime-choice.md`。
>
> 保留本文是因为「为什么不用 CEF OSR」「Direct2D 自绘外壳」这些判断仍然有效，
> 而且里面记的窗口层级结构对排查仍有参考价值。

> 状态：M0 已验证可运行。实测环境 Windows + 系统 Chrome（非自编译内核）。
> 代码：`grancypher/host/`，产物 `harness/out/grancypher_host.exe`。

## 一、为什么是「进程外嵌入」而不是「内嵌渲染器」

| 方案 | 能不能自定义标题栏/侧栏 | 能不能用 Chrome 扩展 | 代价 |
| --- | --- | --- | --- |
| WebView2（旧版） | 能（但只能改 WinUI 那层） | **不能**（这就是要换内核的原因） | — |
| CEF OSR（离屏渲染） | 能 | 能 | 要把每一帧拷出来再合成，输入要自己转发 |
| **Chromium + SetParent 进程外嵌入** | **能**（外壳完全自绘） | **能**（内核就是完整 Chromium） | 内核和外壳的窗口要严丝合缝地对齐 |

选第三条。核心前提是：**旧版能在 WebView2 上做到的功能，在完整 Chromium 上只会更容易**，
所以功能还原的压力在「对齐」，不在「能力」。

## 二、嵌入的基本做法

```
外壳顶层窗口（WS_POPUP，无边框，Direct2D 自绘）
└── GrancypherViewport（WS_CHILD，裁剪容器）
    └── Chrome_WidgetWin_1（内核顶层窗口，SetParent 过来）
        └── Chrome_RenderWidgetHostHWND（真正的网页内容区）
```

1. 用 `CreateProcessW` 启动内核，带 `--app=<url>`、`--user-data-dir`、`--remote-debugging-port`。
2. `EnumWindows` 按 PID 找到内核顶层窗口（**不要用 FindWindow**：内核窗口不是立刻出现的，
   而且 `--app` 窗口的标题是页面标题，不可预测）。
3. `SetWindowLongPtrW` 剥掉 `WS_POPUP|WS_CAPTION|WS_THICKFRAME|...`，加上 `WS_CHILD|WS_VISIBLE`。
   **必须先改样式再 SetParent**，跨进程 SetParent 不会自动改样式。
4. `SetParent`，然后 `SetWindowPos` 定位。

## 三、踩到的坑（都已验证）

### 坑 1：剥掉 `WS_CAPTION` 去不掉 Chrome 的标题栏

这是 M0 第一版最明显的问题：嵌进来之后，游戏画面上方还压着一条 Chrome 自己的标题栏。

原因：**Chromium 的 `--app` 窗口在客户区内部自绘标题栏**（页面标题 + 最小化/最大化/关闭）。
它不属于 Win32 非客户区，所以 `WS_CAPTION` 早就被剥掉了，这条标题栏照样在。

实测数据（Chrome 141，125% DPI）：

```
Chrome_WidgetWin_1            style=0x56000000  pos=(75,45)  size=1285x855
  Chrome_RenderWidgetHostHWND style=0x56300000  pos=(83,81)  size=1270x812
```

`0x56000000 = WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN`，
样式已经干净了；但内容区比窗口矮 36px——那 36px 就是自绘标题栏。

### 坑 2：解法是「顶出去 + 容器裁剪」，而且 inset 必须运行时测量

Win32 的规则是**子窗口会被父窗口的客户区裁剪**。所以：

1. 在游戏区域放一个 `GrancypherViewport` 子窗口当裁剪框；
2. 把内核窗口作为它的子窗口，位置设为 `(-inset.left, -inset.top)`，尺寸加上 inset；
3. 内核自绘的标题栏就落到容器客户区之外，不再被绘制。

`inset` **不能写死**——它随 Chrome 版本和 DPI 变。运行时测量：
找 `Chrome_RenderWidgetHostHWND`（Chromium 的网页内容宿主窗口，类名十几年没变），
它相对内核窗口的偏移就是 inset。

实测（125% DPI）：`left=8 top=36 right=7 bottom=8`。
`top=36` 就是被裁掉的标题栏高度。

验证结果：

```
GrancypherViewport           pos=(75,45)  size=1285x855   ← 游戏区
Chrome_WidgetWin_1           pos=(67,9)   size=1300x898   ← 相对容器 (-8,-36)
Chrome_RenderWidgetHostHWND  pos=(75,45)  size=1285x854   ← 正好压在容器原点
```

窗口缩放到 1040x660 后重新测量、重新定位，依然严丝合缝。

### 坑 3：DPI 感知必须两边一致

外壳必须 `SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)`，
且必须在**创建任何窗口之前**调用。Chromium 是 Per-Monitor V2，外壳不一致的话，
嵌入后的画面会被 DWM 当低 DPI 内容拉伸，整个游戏变糊。

### 坑 4：`--disable-features` 只能出现一次

Chromium 只认最后一次出现的 `--disable-features`。所有要禁的特性必须合并成一条，
所以 `SwitchList` 里禁用的特性单独收集、`Build()` 时统一拼。

### 坑 5：`SetParent` 之后必须 `SWP_FRAMECHANGED`

否则系统不会重算非客户区，窗口会保持旧的边框留白。

## 四、这套方案的边界（诚实记录）

* **Chrome 的标题栏仍然存在，只是看不见。** 它被裁掉了，不是被删掉了。
  所以如果 Chrome 从标题栏弹出什么下拉菜单，也会一起被裁掉。
  `--app` 模式下没有地址栏补全，实际风险很低。
* **彻底干净的做法要改内核**：自编译时把 app window 的 frame view 去掉。
  但这条不在 P0 范围（见 `04-kernel-patch-scope.md`：必须改内核的条目是 0 条），
  所以先用裁剪顶住。
* **`Chrome_RenderWidgetHostHWND` 是内部实现细节**，不是公开 API。
  类名十几年没变，但要留一条降级路径：量不到 inset 就按 0 处理，画面还在，只是带标题栏。
* **内核崩溃/退出时外壳不会自动感知**（M0 没做）。P0 要做：定时检查 `IsRunning`，
  内核没了就显示重连界面。

## 五、M0 已验证清单

- [x] 无边框外壳窗口（`WS_POPUP` + `WM_NCCALCSIZE` 归零 + `WM_NCHITTEST` 自算缩放热区）
- [x] Direct2D 自绘标题栏、三个窗口按钮、左侧图标轨道（DIP 坐标 + `SetDpi`，任意 DPI 锐利）
- [x] 标题栏拖动（`HTCAPTION`）、双击最大化、按钮点击/悬停/按下
- [x] 启动内核进程并等它出窗口
- [x] `SetParent` 进程外嵌入 + 容器裁剪掉 Chrome 自绘标题栏
- [x] 缩放窗口后重排正确
- [ ] CDP 连接（导航 / 扩展加载 / 静音）
- [ ] 内核退出感知与重连
- [ ] 侧栏真实内容、书签栏
