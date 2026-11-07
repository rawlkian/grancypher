# 09 · 扩展加载：唯一可行的路径与三个坑

> 状态：2026-10-27 实测通过。CEF 156.0.14 / Chromium 156.0.8078.48 / Windows x64。
>
> 这是整个重写里**唯一**必须动「内核对外接口」的功能，也是换内核的目的
> （旧版在 WebView2 上靠 monkey-patch 绕过的 `chrome.debugger` 等，
> 现在要靠内核原生能力）。

## 一、没有别的路可走

| 路径 | CEF 156 下是否可用 | 原因 |
| --- | --- | --- |
| `CefRequestContext::LoadExtension` | ❌ | CEF 156 已整体移除扩展 API。`include/` 与 `libcef_dll/` 里 `cef_extension.h` / `cef_extension_handler.h` / `CefExtension` 全部不存在，上游仓库同提交也一样。 |
| `--load-extension` 命令行 | ❌ | Chromium 137 移除（恶意软件滥用）。137–141 可用 `--disable-features=DisableLoadExtensionCommandLineSwitch` 绕过，142+ 绕过也失效。 |
| 注册表企业策略 `ExtensionInstallForcelist` | ❌ | 只支持 crx / 商店扩展，不支持解包目录。 |
| 直接写 `Preferences.extensions.settings.<id>` | ❌ | 扩展设置存在 `Secure Preferences` 里，带 HMAC 校验，手改会被丢弃。 |
| **CDP `Extensions.loadUnpacked`** | ✅ **唯一可行** | 需要 `--remote-debugging-port` + `--enable-unsafe-extension-debugging`。 |

## 二、坑一：`Extensions` 不在 page 级 session 上

CEF 有一个很诱人的进程内 CDP 通道：

```cpp
CefBrowserHost::ExecuteDevToolsMethod(id, method, params)
CefBrowserHost::AddDevToolsMessageObserver(observer)
```

官方文档明确说它不需要激活的 DevTools 前端或 remote-debugging 会话，
所以第一反应是「用它装扩展，连端口都不用开」。

**实测不行。** 挂在 browser 上的通道等价于一条 **page 级 session**，
而 `Extensions` 是 **browser 域**：

```
[cdp] 通道已挂载 browser id=1
[cdp] agent 已附着
      {"id":1,"error":{"code":-32000,"message":"Method not available."}}   ← Extensions.getExtensions
      {"id":2,"error":{"code":-32000,"message":"Method not available."}}   ← Extensions.loadUnpacked
```

`ExecuteDevToolsMethod` 没有 `sessionId` 参数，所以也没法从 page session
跳到 browser session（`Target.attachToBrowserTarget` 返回的 sessionId 无处可用）。

**结论**：扩展加载只能走 browser 端点，而 browser 端点只有 WebSocket。

于是分工定下来：

| 通道 | 级别 | 传输 | 用在哪 |
| --- | --- | --- | --- |
| `DevToolsChannel` | page | 进程内，无端口 | 页面操作（reload / mute / DOM / 截图） |
| `BrowserCdp` | browser | WebSocket + 端口 | `Extensions.*`、`Target.*` |

## 三、坑二：browser 级调用不能在 UI 线程同步等

在 UI 线程里 `recv` 等 `/json/version` 的响应会**死锁**：
该请求要回 UI 线程去收集 target 信息，而 UI 线程正阻塞在 `recv` 上等它。
表现是「TCP 连接建立成功，但一个字节都不回」，而且 `connect()` 是成功的，
所以错误信息会误导人（`响应里没有 webSocketDebuggerUrl`）。

所以 `BrowserCdp` 的所有调用都跑在工作线程上。用 `CreateThread` 而不是
`std::thread`：MinGW 下 `std::thread` 依赖 winpthreads，链接多一层不确定性，
而这里只需要「跑完就退出」。

**但「跑在工作线程」不等于 UI 线程永远不会被拖住**：工作线程的每一条 CDP
请求照样要回 UI 线程应答，只要 UI 线程同步等这个线程收尾（`WaitForSingleObject`），
对撞就回来了——只是换了两个人在对撞。角标轮询的 `Stop()` 就是这么冻结外壳的：
扩展的 SW 在页面加载期间没空回话，一轮求值熬满 4.5 秒超时，`Stop()` 熬满
6 秒上限，这期间整个外壳点不动。

于是这条约束的真正形式是：**等待必须可被打断**。`SetCdpInterruptEvent()`
给调用线程装一个事件，CDP 内部所有 socket 等待（切片 100ms）、握手、重试
休眠都检查它；事件一置起，本线程最多一个切片就收。角标轮询和扩展装载线程
各自把自己的 `stop_event_` 装上，`Stop()` / 析构的等待因此只是几十毫秒。

## 四、坑三：`/json/version` 是美化输出

CDP 的方法结果是紧凑 JSON：

```json
{"id":2,"result":{"extensions":[{"id":"fjnek...","name":"...","enabled":true}]}}
```

但 `/json/version` 和 `/json/list` 是**美化输出**，冒号后面有空格：

```json
"webSocketDebuggerUrl": "ws://127.0.0.1:9222/devtools/browser/e738f5d7-..."
```

只认 `"key":"` 的解析器会得到「响应 200 但找不到字段」。解析器必须跳过
冒号后的空白。`browser_cdp.cc` 的 `FindValueStart` 就是干这个的。

另外：内核的 DevTools HTTP 服务器**不支持 HTTP/1.0**，会回一个空响应
（连接直接关掉）。必须 HTTP/1.1。

## 五、实测结果

```
[cdp] 通道已挂载 browser id=1
[cef] 探针：走 browser 级 WebSocket 装扩展 D:\...\harness\probe_extension
[cdp] browser 级 CDP 已连接 /devtools/browser/e738f5d7-b556-478b-9b2c-fc6980406038
[cef] 探针：loadUnpacked 成功 id=fjnekpbggbngpggkjjldfecgdolijhlg
[cef] 探针：已装扩展 {"id":2,"result":{"extensions":[
        {"id":"fjnekpbggbngpggkjjldfecgdolijhlg","name":"Grancypher API Probe",
         "version":"1.0","path":"D:\\...\\probe_extension","enabled":true}]}}
```

复现方式：

```bash
GRANCYPHER_PROBE_CDP=<扩展目录> GRANCYPHER_DISABLE_GPU=1 \
  harness/out/grancypher_host.exe
# 然后看 grancypher_host.log 里的「探针」行
```

## 六、遗留问题

1. **端口**：现在固定 9222。本机实测 Windows 保留区间是 **9323–9422**
   （`netsh int ipv4 show excludedportrange protocol=tcp`），选在里面的端口
   bind 会报 `WSAEACCES 0x271D`。正式版应当用 `PickFreePort()` 动态挑一个，
   并处理「端口被占 → 内核起不来调试端点」的情况。
2. **调试端口是暴露面**：`--remote-debugging-port` 监听 127.0.0.1，
   同机其他进程可以连上来控制内核。发行版应当只在需要装扩展时临时开，
   或者用 `--remote-allow-origins` 收紧。
3. **扩展 ID 由路径决定**：同一个目录永远得到同一个 ID。换目录 = 换 ID =
   扩展的 `chrome.storage` 数据丢失。旧版把这个记在
   `BrowserExtensionEntry.extension_id` 里，新版必须沿用。
