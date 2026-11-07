# 11 · 页面注入脚本与消息通道

> 2026-10-27。对应 `01-rewrite-scope.md` 的 A8（页面加载自动裁切）、
> A9（Size 档位变化强制适配）、A10（手动适配）、A13（隐藏滚动条 /
> 元素拖拽开关）。
>
> 涉及文件：`host/page_script.*`、`host/page_bridge.*`、
> `host/cef_host.cc`（渲染进程侧）、`host/main.cc`（适配算法）。

## 一、为什么整段搬旧版 JS，而不是重写

旧版 `Services/PageCustomizationService.cs` 里的 `GameViewportScript`
（约 200 行）不是「随手写的适配逻辑」，而是**对 GBF 页面 DOM 的逆向结论**：

| 结论 | 具体表现 |
| --- | --- |
| 三层容器结构 | `#mobage-game-container` / `#gree-game-container` → `#wrapper` |
| 左侧菜单的位置 | 是 game 容器的**上一个兄弟节点**，宽度 40–100px 时才是菜单 |
| Size 档位靠 CSS `zoom` | 不是改宽度，是改 zoom |
| 中间档会删掉 inline zoom | 所以必须读 computed style，不能假设「没写就是最大档」 |
| Size 切换可能整个替换容器 | 不能把测量基线重置，否则会把恢复的 Size 当成首次加载 |
| 页面加载会自己恢复上次 Size | 那也改 zoom，不能当成「用户点了档位」 |
| 判定「已裁切」看左边缘 | `gameRect.left <= 2` |

每一条都是踩出来的。重写等于重新踩一遍，而且没有回归手段。
所以只做**最小改写**：把 `window.chrome.webview.postMessage(...)` 换成
`window.cefQuery({request})`，其余逻辑逐行保留。

## 二、注入时机：只能是 `OnContextCreated`

CEF **没有** WebView2 的 `AddScriptToExecuteOnDocumentCreated`。可选项只有两个：

| 位置 | 跑在 | 时序 | 结论 |
| --- | --- | --- | --- |
| `CefLoadHandler::OnLoadStart` 里 `ExecuteJavaScript` | 浏览器进程 | 导航刚提交，JS 上下文可能还是**旧文档**的 | ❌ 会注入到上一页 |
| `CefRenderProcessHandler::OnContextCreated` | 渲染进程 | V8 上下文刚建好、页面一行 JS 都没跑 | ✅ 真正的 document_start |

代价：`CefExecuteProcess` 不能再传 `nullptr` 当 `CefApp`，必须给一个实现了
`CefRenderProcessHandler` 的对象（`cef_host.cc` 里的 `RenderApp`）。

配置怎么从浏览器进程传到渲染进程：`CefBrowserHost::CreateBrowser` 的
`extra_info` → `CefRenderProcessHandler::OnBrowserCreated`。不能直接读
`AppSettings`——那是浏览器进程的对象。

```cpp
// 浏览器进程
CefRefPtr<CefDictionaryValue> extra_info = CefDictionaryValue::Create();
extra_info->SetBool("auto_crop", config.auto_crop_game_content);
extra_info->SetBool("element_dragging", config.element_dragging_enabled);

// 渲染进程
void OnContextCreated(browser, frame, context) override {
  if (!router_) { router_ = CefMessageRouterRendererSide::Create(config); }
  router_->OnContextCreated(browser, frame, context);   // 先装 window.cefQuery
  if (frame->IsMain()) {
    frame->ExecuteJavaScript(BuildDocumentStartScript(script_config), frame->GetURL(), 0);
  }
}
```

顺序不能反：脚本一执行就可能上报，通道没装好那次上报就丢了。

## 三、消息通道：`CefMessageRouter`

旧版 `chrome.webview.postMessage(string)` 的等价物是 `CefMessageRouter`：

| 进程 | 对象 | 干什么 |
| --- | --- | --- |
| 渲染 | `CefMessageRouterRendererSide` | 往每个 V8 上下文注入 `window.cefQuery` / `window.cefQueryCancel` |
| 浏览器 | `CefMessageRouterBrowserSide` | 收消息，交给 `Handler::OnQuery` |

**两侧的 `CefMessageRouterConfig` 必须完全一致**（默认就是 `cefQuery` /
`cefQueryCancel`），否则浏览器进程永远收不到。

另外两个容易漏的点：

1. `CefClient` 和 `CefRenderProcessHandler` **都没有** `GetMessageRouter()`
   这种「挂上去就行」的钩子。两侧都要自己建、自己在
   `OnProcessMessageReceived` 里转发。
2. `Handler` 是**普通类**（不带引用计数），路由器只存裸指针。所以
   `PageBridge` 额外继承了 `CefBaseRefCounted`，并且 `Attach` 之后必须活到
   `router()->OnBeforeClose(browser)` 之后。

`cefQuery` 的 `onSuccess` / `onFailure` **是可选的**（wrapper 里只有
`HasValue` 时才校验类型），所以 JS 侧只传 `request` 就够。但 `OnQuery`
必须回一次 `callback->Success()`，否则非持久查询会一直挂着。

## 四、消息表

沿用旧版「前缀 + 冒号分隔」格式，两边能逐条对照。尺寸单位都是 **CSS px**。

| 消息 | 方向 | 含义 |
| --- | --- | --- |
| `grancypher:game-width:<内容宽>:<视口宽>` | 页面 → 宿主 | 页面自己量到的（自动裁切） |
| `grancypher:game-refit:<内容宽>:<视口宽>` | 页面 → 宿主 | 宿主要求重量，非强制 |
| `grancypher:game-fit-now:<内容宽>:<视口宽>` | 页面 → 宿主 | 宿主要求重量，强制适配 |
| `grancypher:game-size-changed` | 页面 → 宿主 | 用户点了 Size 档位 |
| `grancypher:game-layout-changed` | 页面 → 宿主 | 页面自己觉得布局变了 |

后续模块（快捷键 D1–D5、页面光标、用户脚本 G1/G2、扩展桥）往这张表里加
前缀即可，分发结构已经按「前缀 → 处理器」写好了。

## 五、宿主侧适配算法

思路和旧版 `MainWindow.ResizeToKnownGameWidths` 一致，单栏版：

```
correction_dip = (内容宽 - 视口宽) × 游戏区宽(DIP) / 视口宽
目标窗口宽(px) = 当前窗口宽(px) + round(correction_dip × DPI 缩放)
```

**为什么不用「游戏宽度 + 侧栏宽度 + 边框宽度」直接算**：侧栏、皮肤边框、
DPI 缩放三者叠加后的实际占用在每个 DPI 下都不一样，写死会交替出现
「右边留黑边」和「画面被切掉」。测差值再补，就不依赖这些常量。

三条触发路径：

| 路径 | 触发 | 防抖 | 强制 |
| --- | --- | --- | --- |
| 自动裁切（A8） | `game-width` 上报 | 无（直接落地，靠死区防抖） | 否 |
| Size 档位（A9） | `game-size-changed` | 650ms 后重新测量 | 是 |
| 手动适配（A10） | 侧栏第 4 项 / 将来正式按钮 | 无 | 是 |

防抖死区（照搬旧版）：自动路径下「只往大长 ≤16px」时不动；两条路径都要求
变化 ≥3px 才 `SetWindowPos`。没有这两个阈值，游戏画布宽度在 1px 上下浮动
就会看起来一直在抖。

650ms 是照搬旧版 `FitWindowToGameContent` 的 `Task.Delay(650)`：GBF 切 Size
会改 CSS zoom，中间还有一次容器重建，太早量会拿到过渡态。

## 六、A13：滚动条与元素拖拽

**隐藏滚动条**走 CDP 的 `Emulation.setScrollbarsHidden`（进程内
`ExecuteDevToolsMethod`），不注入 JS、不改 `overflow`：

* 注入 JS 改 `overflow` 会覆盖扩展写的 CSS，还会让固定定位元素跑位；
* `Emulation` 域是渲染层的开关，页面完全感知不到。

`Emulation` 的状态不保证跨导航存活，所以每次主框架 `OnLoadEnd` 都重新压一遍
（旧版也是在 `NavigationCompleted` 里重做）。

**元素拖拽开关**是 document-start 脚本里的一段：`dragstart` 捕获阶段
`preventDefault()`。运行时切换用 `BuildElementDraggingScript()` 单独改全局量，
不重装监听器。

### 游戏区圆角

游戏区和竖栏不再各自画圆角，也不在页面里铺角遮罩。内容（游戏区 + 竖栏）
直接铺到窗口边，四个角由窗口自身的 DWM 圆角裁剪，圆角外面透出桌面：

* 早期版本试过 `SetWindowRgn`：CEF 的 DirectComposition 表面会把被排除的
  区域合成成**黑色楔形**，不可用。
* 之后改成页面内 `radial-gradient` 遮罩（`#grancypher-pane-corners`），
  但遮罩是一块外壳色的涂块，压在深色游戏画面上像贴了白色圆角贴纸，
  和窗口边不连续。已全部移除。
* 现在 `outer` 布局四边距为 0，CEF 子窗口和竖栏顶到窗口边；DWM 的
  `DWMWCP_ROUND` 会裁掉整个窗口表面（包括子窗口内容），底部两角因此是
  真正的圆角，不需要任何页面脚本。
* 竖栏不铺自己的底色，直接透出窗口表面，标题栏 / 竖栏 / 窗口边是同一块
  表面；只保留贴游戏区一侧的一条淡分隔线。
* `harness/tools/probe_game_corners.py` 验两件事：页面里没有角遮罩节点；
  游戏内容和竖栏都顶到窗口边，竖栏底色等于窗口底色。

## 七、实测记录（2026-10-27）

`harness/tools/probe_page_script.py` 的输出：

```
页面加载完成: True
page target: グランブルーファンタジー | https://game.granbluefantasy.jp/#top

hostname: game.granbluefantasy.jp (True)
  window.cefQuery                            function
  window.__grancypherFitGame                 function
  window.__grancypherRefit                   function
  window.__grancypherElementDraggingEnabled  boolean
  window.__grancypherIdentityResizeGuard     object
  window.__grancypherAutoCrop                True

__grancypherRefit(true) -> 321
模拟 Size 档位变化 -> sent

---- 外壳日志里的相关行 ----
  [page] 消息通道已挂载（window.cefQuery → PageBridge::OnQuery）
  [app] 游戏区适配：窗口宽 463 → 524（内容 321 / 视口 272）
  [cef] 已隐藏页面滚动条
  [page] 页面报告 Size 档位变化
  [app] 布局变化 → 650ms 后重新测量（强制）
  [app] 重新测量游戏宽度（强制）
```

数值自洽验算（DPI 缩放 1.25，皮肤边框 19.2 DIP）：

* 窗口 463px → 客户区 370.4 DIP → 游戏区 = 370.4 − 60(侧栏) − 38.4(边框) = **272** = 上报的视口宽 ✓
* 修正量 = (321 − 272) × 272/272 = 49 DIP → ×1.25 = 61px → 463 + 61 = **524** ✓
* 524px → 游戏区 = 524/1.25 − 60 − 38.4 = **321** = 内容宽 ✓ → 收敛，不再动

`probe_embed.py child` 同时确认：**峰值 0 个多余窗口**，只有 1 个 page target。

## 八、踩过的坑

1. **`WM_GETMINMAXINFO` 的最小尺寸写死了 720 DIP。**
   GBF 选「小」Size 时画布只有 ~320 CSS px，自动裁切算出的目标宽度（约
   420 DIP）被系统顶回 720 DIP，日志里出现「900 → 524」但窗口纹丝不动。
   改成按「侧栏 + 皮肤边框 ×2 + 180」算（180 是旧版的下限）。

2. **`DISALLOW_COPY_AND_ASSIGN` 会把隐式默认构造吃掉。**
   它展开出一个 `= delete` 的拷贝构造，那也是「用户声明的构造函数」，
   于是 `new RenderApp()` 报 `no matching constructor`。加一行
   `RenderApp() = default;` 即可。

3. **`StartsWith` 的前缀顺序。** `grancypher:game-fit-now:` 和
   `grancypher:game-refit:` 没有公共前缀冲突，但判定时仍然先比最长的那条，
   避免以后加前缀时踩到。

4. **观察者必须在建内核之前挂上。** 脚本在 document-start 就会上报第一帧，
   晚一步挂 `PageMessageObserver` 就会丢掉那次测量，表现为「首帧不裁切」。

## 九、遗留

* **分屏（P2）**：`ApplyGameFit` 目前是单栏版。旧版
  `ResizeToKnownGameWidths` 要按左右两栏各自的内容宽算两个修正量，
  结构上留了扩展位（`OnGameMeasured` 里没有写死单栏假设）。
* **侧栏入口**：A10 现在挂在左侧图标栏第 4 项（临时占位，图标换成了四角
  括号）。正式侧栏 B1–B8 落地时要挪到独立按钮上，图标换回缓存。
* **`identity_resize_guard`**：脚本已装，但「弹窗时撑宽窗口」的逻辑属于
  账户切换流程（E 系列），还没实现，所以守卫目前是空转。
