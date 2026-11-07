# 接入 Chromium

> 目标：**S1 空壳**——`chrome.exe --grancypher-shell` 弹出一个无边框透明窗口，里面打开 GBF。
> 全程约 4 处改动、不到 40 行 patch。

---

## 0. 前置

Chromium 源码已按 `chromium/BUILD.md` 拉好并能编译。**先确认原版能编译通过，再动任何代码**——否则出错分不清是你的问题还是环境问题。

---

## 1. 放代码

把 `grancypher/views/` 和 `grancypher/BUILD.gn` 复制到源码树：

```
src/grancypher/
├─ BUILD.gn
└─ views/
   ├─ grancypher_shell_view.{h,cc}
   └─ grancypher_window.{h,cc}
```

## 2. 让 chrome 依赖它

`chrome/browser/ui/BUILD.gn`，找到 `source_set("ui")`（或 `component("ui")`），在 `deps` 里加一行：

```gn
deps = [
  # ... 原有内容 ...
  "//grancypher:grancypher_shell",
]
```

## 3. 加命令行开关

`chrome/common/chrome_switches.h`：

```cpp
extern const char kGrancypherShell[];
```

`chrome/common/chrome_switches.cc`：

```cpp
const char kGrancypherShell[] = "grancypher-shell";
```

## 4. 挂启动入口

`chrome/browser/ui/startup/startup_browser_creator_impl.cc`，在 `StartupBrowserCreatorImpl::OpenTabsInBrowser()` 的开头插入：

```cpp
#include "grancypher/views/grancypher_window.h"

// ...
bool StartupBrowserCreatorImpl::OpenTabsInBrowser(Browser* browser,
                                                  ...) {
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kGrancypherShell)) {
    static grancypher::GrancypherWindow* window = nullptr;
    if (!window)
      window = grancypher::OpenGrancypherWindow(profile_->GetProfile());
    return true;
  }
  // ... 原有逻辑 ...
}
```

> 这段是**临时入口**。S3 之后应该换成自己的 `Browser` 子类或独立 `ChromeContentBrowserClient`，
> 不要长期挂在 startup 里。

## 5. 编译运行

```bash
autoninja -C out/Release chrome

out/Release/chrome.exe ^
  --grancypher-shell ^
  --user-data-dir=D:\tmp\gc-profile ^
  --load-extension=D:\path\to\Tarou ^
  --no-first-run --no-default-browser-check
```

---

## 6. S1 验收清单

**这一关不过，方案就要重新评估。** 逐条打勾：

| # | 验收项 | 不过说明什么 |
| --- | --- | --- |
| 1 | 窗口出现，四角透明（能看到桌面） | `transparent` / `kTranslucent` 没生效 |
| 2 | 圆角是硬边，没有毛边 | `SetWindowRgn` 正常（L2 达标） |
| 3 | GBF 能加载、能登录 | WebContents 与 Profile 正常 |
| 4 | 鼠标、滚轮、键盘输入正常 | 输入路由有问题 |
| 5 | 中文输入法能打字 | IME 在透明窗口上的问题（**高风险**） |
| 6 | 125% / 150% 缩放下不模糊 | DPI 处理 |
| 7 | 太郎能加载（`--load-extension`） | 扩展与自定义窗口的兼容性（**高风险**） |
| 8 | 关窗不崩、不残留进程 | 生命周期管理 |

第 5、7 条是最可能翻车的地方，优先验证。

---

## 7. 已知的坑

| 现象 | 原因 | 处理 |
| --- | --- | --- |
| 窗口全黑 / 不透明 | `params.transparent` 在部分平台需配合 `opacity` | 两个都要设 |
| 圆角外有黑边 | `SetWindowRgn` 与 layered 冲突 | 先去掉 region，只留 transparent 验证 |
| 输入法候选框位置错乱 | 透明窗口的 IME 定位 | 需要 `Widget` 层配合，可能要 patch |
| 扩展加载失败 | `--load-extension` 需 `--disable-extensions-except` 配合 | 两个参数一起给 |
| 页面白屏 | WebContents 没拿到 Profile 的 BrowserContext | 检查传入的是 `Profile*` 而非 `OffTheRecordProfile` |

---

## 8. 下一步（S2）

S1 通过后：

1. 把 `rail_` 的 `chrome://version` 换成 `chrome://grancypher/`（需要注册 WebUI）
2. `grancypher_shell_view.cc` 里加分隔条（`views::Separator` + 拖动逻辑）
3. `webui/index.html` 从原型搬进去

WebUI 注册要动两个文件：

- `chrome/browser/ui/webui/chrome_web_ui_configs.cc` 加 `RegisterWebUIConfig<GrancypherUIConfig>()`
- 新增 `GrancypherUI`（`content::WebUIController`）+ `GrancypherUIConfig`（`content::WebUIConfig`）

这部分等 S1 跑通再写，因为 S1 可能改变窗口模型。
