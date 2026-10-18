# 裁切后右侧点击失效调查

## 用户环境

- 浏览器 0.4.8。
- Windows 显示缩放 220%，页面缩放 130%。
- 用户确认没有安装其他调整画面大小的扩展。
- 紧贴游戏画面裁切后，右侧一条竖向区域不响应；拉宽窗口露出黑边后恢复。
- “高分辨率模式”已确认指浏览器设置中的“高分辨率优化”。

## 已确认的代码事实

核对 `v0.4.8` 和当前源码：`BrowserZoomScript` 与
`PageCustomizationService` 完全一致，主窗口裁切计算也采用相同方式。
页面缩放通过根元素 CSS `zoom` 实现；游戏宽度通过 wrapper 的
`getBoundingClientRect()` 测量，再根据 WebView 当前视口宽度和实际控件宽度
换算为窗口物理像素。裁切流程只调整窗口宽度，没有自定义游戏点击坐标。

0.4.8 的 `HighDpiOptimizationEnabled` 被设置窗口、书签管理窗口和弹出窗口
用于初始尺寸换算。主窗口初始化、游戏 WebView 和主窗口裁切逻辑均不读取
这个开关。因此，不能仅凭开关打开时出现现象，就认定该开关直接缩小了
主游戏窗口的点击边界。Windows DPI 缩放本身仍可能参与问题。

## 验证结果

新增 `tests/ExtensionHostProbe/CropInputProbe.cs`，使用实际 MainWindow、
WinUI WebView2、生产页面缩放与裁切脚本，隔离账户配置并拦截测试地址。
使用真实 Windows 鼠标输入，测试：

- 130% 页面缩放。
- 高分辨率优化开关打开/关闭。
- 游戏容器 CSS zoom 1 / 1.5。
- 紧贴裁切 / 额外增加 32 物理像素宽度。
- Canvas 宽度的 50%、75%、90%、98% 位置。

本机实际 Windows DPI 为 150%，WebView2 Runtime 为 155.0.4283.45。
32 个位置的 DOM 点击和 Canvas 坐标检查全部通过。
追加读取本机缓存中的 DeNA createjs-shell 引擎，在隔离页面使用其桌面
pointer handler，并检查引擎 click 坐标，同样全部通过。引擎文件只读，
未加入仓库。编译为 0 警告、0 错误。

测试期间发现该引擎单独加载时不会直接消费桌面 mousedown，测试 fixture
因此接入其 `_handlePointerDown` / `_handlePointerUp` 桌面桥接接口后再检查
引擎响应。这是测试页面初始化修正，不是生产问题的根因或修复。

## 当前结论与尚缺证据

尚未复现用户的 220% Windows DPI 与实际地图页面，不能确认根因，也不能
宣称已修复。150% 下的通过结果不覆盖 220% 场景，也不覆盖地图本身的 DOM
遮挡、事件桥接或用户所用 WebView2 Runtime。

优先排查 220% DPI、130% CSS zoom、紧贴裁切组合下的输入边界与页面命中：

1. 无效区域是否收到 pointerdown / mousedown；若收不到，优先检查宿主
   WebView 输入裁切和 DPI 映射。
2. 收到事件时，`elementsFromPoint()` 是否命中地图 Canvas；若命中其他
   元素，检查遮挡元素及其 pointer-events。
3. 若命中 Canvas，比较裁切与拉宽前后的 Canvas 显示边界、位图尺寸和
   游戏引擎事件坐标，确认是否发生布局或桥接坐标变化。

`tools/Inspect-GameInput.js` 可在问题页面开发者控制台执行，记录上述页面
几何和事件数据。运行后先点击失效位置，再拉宽窗口点击同一游戏位置；
查看 `window.__grancypherInputInspection.samples`。`stop()` 移除监听器。
脚本不修改页面布局，不读取账户资料，不请求网络。

未修改生产裁切或鼠标行为；没有加入未经复现验证的固定黑边补偿。

## 2026-10-17 补充复现信息

用户确认：130% 页面缩放时第89章入口无响应，但同一纵列下方的 banner
及 multibattle 按钮可点击；降到120%或以下，第89章恢复响应。
这使“整条右侧宿主输入区域被截断”的解释优先级下降，但不能单凭截图
确认地图由 Canvas 绘制，也不能确认根因是引擎坐标换算。

下一次取样应保留同页的三个对照：130%点击第89章、130%点击下方可用
按钮、120%点击第89章。页面跳转后需重新安装诊断脚本，并分别导出。
脚本现在补充事件目标及祖先、按下/释放/取消事件，以及画布显示坐标
到位图坐标的换算。换算值是几何参考，不代表实际游戏引擎使用的坐标。
可用 `window.__grancypherInputInspection.label = '120%'` 标记对照组，
用 `copy(window.__grancypherInputInspection.export())` 在开发者控制台复制结果。
若事件已到达地图，应继续比较地图局部遮挡、实际事件处理与引擎命中范围。

用户提供的130%实际页面记录包含5组完整 pointerdown / mousedown /
pointerup / mouseup / click，目标及命中栈首项均为 `.prt-quest-canvas`。
Canvas 显示尺寸416×337.99、位图640×520，点击参考位图坐标约为
(540, 307.70)及(527.69, 301.55)，均在画布内。记录 DPR 为1.5，
不能继续把先前提到的220%当作这次采样的实际 DPR。
这些证据排除了采样位置的宿主输入丢失与 DOM 覆盖；尚未记录真实引擎坐标。

`tools/Inspect-GameStage.js` 临时记录现有 Stage 输入入口调用前后的坐标，
不改传参或返回值。用于区分桥接输入偏差、引擎坐标偏差与后续命中问题。
若没有捕获记录，需检查实际入口，不可把空结果当作引擎没有收到输入的证明。

第二次用户采样捕获3组 Stage.handleEvent 的 mousedown / mouseup。输入
page=(346,194)，参考位图坐标=(532.31,298.47)，stage.mouseX/Y 在调用
前后均为(392.31,216.93)，没有更新；不能把旧坐标与当前点击的差直接
当作缩放换算误差。本机缓存的 DeNA 引擎 handleEvent 不直接消费
mousedown/up，仍需查实际页面的桌面鼠标桥接与处理顺序。
`tools/Inspect-GameListeners.js` 在 DevTools 控制台读取 Canvas 到 window
的原生和 jQuery 鼠标处理函数源码并复制，用于检查真实事件入口与边界判断。
不需要继续点击或修改游戏状态；不采集 handler 之外的业务对象或请求。

## 已定位的桌面触摸桥接边界冲突

第三份用户记录中的 window jQuery mousedown 处理函数与本机缓存
`js/lib/locallib.js` 的 `util/touch` 模块一致：先调用边界函数 `f(e)`，
通过后才合成 touchstart / touchmove / touchend 交给地图引擎。
在 JSSDK 侧栏布局分支，它每次计算水平边界为：

```js
const container = $(Game.gameContainer.selector);
right = (container.offset().left + container.width()) * container.css('zoom');
```

根元素130% CSS zoom 不在 container 自身的 computed zoom 中。结合
实际快照，container CSS 宽约321.026、自身 zoom=1，画面宽417.333，
但桥接边界约321.026。clientX=346 因而被 f(e) 拒绝，无法合成
touchstart，解释了 Stage 坐标未更新以及普通 DOM 按钮仍然可点。
120%时同一章节是否恢复取决于该入口的实际位置是否落回错误边界内，
不应把120%当作游戏或 WebView 的固定输入上限。

`tests/BrowserZoomProbe` 已新增实际 WebView2 隔离页面的边界表达式
复现和原生浏览器缩放对照，运行通过；原有缩放生命周期检查也通过。
编译报告 WindowsBase 程序集版本冲突警告，运行退出码0。
该测试是边界模型验证，不是游戏端到端验证，也没有改变生产缩放方式。
此前 Canvas 探针直接调用 Stage pointer handler，跳过这段 util/touch
过滤，因此通过结果无法排除这里的冲突。

后续修复需使页面显示缩放与游戏输入的坐标系统一致，同时验证主/副窗口
独立缩放、导航保存、游戏 Size 设置及裁切；WinForms 的原生缩放对照
不能冒充 WinUI 宿主已有可直接使用的 ZoomFactor 接口。

## 修复与验证（2026-10-17）

新增 `GameInputBoundaryScript`，在游戏页面文档创建时接入命名 AMD 模块
`util/touch`。仅为该模块提供局部 jQuery 依赖代理：容器 width 读取按
`rect.right / ownZoom - offset.left` 返回，使原有边界表达式的结果等于
实际显示右边界；width 设置、其他元素和模块继续调用原始 jQuery。
不修改点击坐标、触摸事件、游戏源码文件、全局 jQuery 或插件 CSS，
不使用 eval；define 的 AMD 属性通过 Proxy 保留。
原有浏览器缩放、游戏 Size 与裁切逻辑继续使用原实现。

验证结果：

- `BrowserZoomProbe`：未修正时复现拒绝 x=346；修正后90个位置通过，
  覆盖页面缩放0.5/1/1.2/1.3/2.5、Size 1/1.5/2、左偏移、Mobage/GREE。
  分别运行仓库内简化模型、缓存中的原始 util/touch + 原始 jQuery 2.0.3，
  均通过；全局 jQuery、无关模块依赖与 define.amd 保留，导航后继续生效。
- 实际 WinUI MainWindow：原始 util/touch + 原始 DeNA 引擎，开启真实
  desktop-to-touch 输入路径，通过32个 Windows 鼠标点击及引擎命中检查。
  覆盖130%、高分辨率优化开/关、Size 1/1.5、紧贴裁切/加宽32物理像素、
  Canvas 宽度50/75/90/98%。DPI=1.5，Runtime=155.0.4283.62。
- 正式 Release x64 程序编译通过：0警告、0错误。

实际在线第89章仍需用户使用新构建确认；上述测试未操作在线游戏或账户。
若游戏将来更名或重构 util/touch 模块，需重新检查该兼容入口。

2026-10-18候选实现已移除上述AMD依赖代理，改为原生响应阶段仅修正
util/touch 中的边界公式，保持 define 与 jQuery 原样。仍通过90个坐标、
32次实际窗口点击及多进程缓存重启验证；详见 Renderer-Startup-Investigation.md。
