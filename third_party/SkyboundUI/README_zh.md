# Skybound UI · Steam GBF 风格 C++ 组件库

一套独立的 **Qt 6 Widgets / C++17 / CMake** 组件库，参考所给 Steam 版 GBF 界面的视觉语言重建。核心包括米白 Stats 面板、银灰与旧金属边框、青蓝宝石按钮、深色底部工具栏及青灰色滚动条。

**这是参考风格的可运行组件实现，不是官方组件库，也不宣称逐像素还原。** 左侧面板与滚动条根据截图和整体视觉语言重新设计；未将尚未取得的官方原始样式冒充成提取成果。包内不使用官方游戏图片、角色、字体文件或账号数据。

## 先看效果

- `docs/gallery.png`：实际 C++ 程序运行的组件图鉴。
- `docs/browser.png`：无地址栏的浏览器外壳示例。
- `docs/popup.png`：真实弹出面板运行图。
- `docs/titlebar.png`：独立 `TitleBar` 组件运行图。
- `docs/gallery_150pct.png`：150% DPI 下的实际运行截图。
- `docs/VALIDATION.md`：构建、交互和 DPI 检查记录。

## 风格与绘制

- 米白到青灰的细腻渐变，配合干净的暖银色金属边框。
- 面板默认使用无花纹四角与简洁标题栏；标题两侧的宝石可以单独开启。保留细分隔线、深色资源行与金色 Rank 进度。
- 青蓝玻璃质感按钮，带高光、金属包边和圆弧盾形导航样式。
- 默认、悬停、按下、选中、禁用状态统一；选中状态追加金色宝石标记。
- 窗口、边框、按钮、图标、宝石和主要输入框使用 **QPainter 连续矢量路径**；没有从截图阈值抠边，避免碎点、缺口和不干净的透明底。
- 绘制使用逻辑像素，由 Qt 处理 DPI；交付自带源码，可以直接调整颜色、几何和间距。

Qt 的文字与原生弹出窗口在不同系统上仍受字体、平台插件和系统合成器影响。本次实际验证平台为 Linux/Qt 6.4.2，未在 Windows/macOS 原生桌面运行。

## 构建

需要 C++17 编译器、CMake 3.21+、Qt 6.2+ 的 Widgets。测试另外使用 Qt Test。

Windows：在与 Qt 版本匹配的 MSVC 开发者命令提示符中执行：

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH="C:/Qt/6.x.x/msvc2022_64"
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Linux/macOS：将 `CMAKE_PREFIX_PATH` 换成自己的 Qt 目录；Qt 在默认搜索路径中时可以省略。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 4
ctest --test-dir build --output-on-failure
```

不构建测试时增加 `-DBUILD_TESTING=OFF`，只需 Qt Widgets。MSVC 和 MinGW 的 Qt 包不能混用。

运行 `skybound-gallery` 查看并操作所有主要控件。运行 `skybound-browser` 查看布局示例。Windows 多配置构建的程序通常位于 `build/Release/`。包内交付源码，**没有 Windows EXE，也没有打包 Qt 运行库**。

## 集成到现有项目

```cmake
add_subdirectory(third_party/SkyboundUI)
target_link_libraries(MyBrowser PRIVATE Skybound::UI)
```

最小示例：

```cpp
#include <SkyboundUI/SkyboundUI.h>
#include <QVBoxLayout>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    Skybound::install(app);

    Skybound::Window window;
    window.setWindowTitle("GranCypher");
    window.resize(1100, 760);
    auto layout = static_cast<QVBoxLayout*>(window.contentWidget()->layout());

    auto panel = new Skybound::Panel("Stats");
    auto rows = new QVBoxLayout(panel->contentWidget());
    rows->setContentsMargins(0, 0, 0, 0);
    rows->addWidget(new Skybound::StatRow("Rank", "180", Skybound::Accent::Gold));
    auto action = new Skybound::Button("Confirm");
    action->setGlyph(Skybound::Icon::Check);
    rows->addWidget(action);
    layout->addWidget(panel);

    window.show();
    return app.exec();
}
```

也可安装后引用：

```sh
cmake --install build --prefix /path/to/install
```

```cmake
find_package(SkyboundUI CONFIG REQUIRED)
target_link_libraries(MyBrowser PRIVATE Skybound::UI)
```

## 组件与接口

| 类 / 功能 | 用途 | 关键接口 |
|---|---|---|
| `Panel` | 米白 / 深色面板与简洁标题 | `contentWidget()`、`setTitle()`、`setTone()`、`setTitleGemsVisible()` |
| `Button` | 主按钮、金属按钮、危险按钮、盾形导航按钮 | `setVariant()`、`setGlyph()`；继承 `clicked/toggled` |
| `LineEdit` | 输入 / 搜索 / 地址输入 | `setSearchVisible()`；继承选择、编辑、输入法、剪贴板行为 |
| `ComboBox` | 带矢量箭头的下拉框 | 继承 `addItems/currentIndexChanged` |
| `Toggle` | 宝石拨动开关 | `setChecked()`、`toggled(bool)` |
| `CheckBox` | 金属包边复选框 | 原生勾选、三态及键盘操作 |
| `RadioButton` | 宝石单选框 | 原生互斥；可配合 `QButtonGroup` |
| `ProgressBar` | Rank / Class / 资源进度 | `setValue()`、`setAccent()`、`setTextVisible()` |
| `StatRow` | 图标、标签、数值资源行 | `setValue()`、`value()`；窄标签省略，完整内容提供工具提示 |
| `Badge` | 连接状态、等级与提示徽章 | 文本及 `Accent` |
| `Separator` | 水平 / 垂直装饰分隔线 | `Qt::Horizontal/Vertical` |
| `ScrollBar` | 主题化的原生滚动条 | 范围、步长、键盘、拖动均由 `QScrollBar` 提供 |
| `TabBar` | 金属标签页、关闭与拖动排序 | `currentChanged`、`tabCloseRequested`、`setMovable()` |
| `Toolbar` | 深金属工具栏背景 | 添加普通 Qt 布局和按钮 |
| `Popover` | 临时浮层 | `contentWidget()`、`openAt()`；支持 Escape 关闭 |
| `Dialog` | 真正的 Qt 对话框 | `contentWidget()`；继承 `open/exec/accept/reject` |
| `TitleBar` | 独立窗口标题栏、图标和三键控制 | `setTargetWindow()`、`setTitle()`、`setTitleIcon()`；支持请求信号 |
| `Window` | 无边框顶层窗口 | `contentWidget()`；标题拖动、双击最大化、边缘缩放、窗口按钮 |
| `paintIcon/paintGem/paintPanel` | 自定义控件扩展绘制 | 可在自己的 `paintEvent` 中调用 |

`install(app)` 同时主题化 Qt 原生菜单、工具提示、滑块、列表、表头与基础按钮。它会设置应用的全局调色板、Fusion 基础样式和 QSS；集成时应由本主题统一管理外观，不建议叠加另一套全局 Qlementine/Fluent QSS。

自定义控件都包含 Qt 元对象，可使用 `qobject_cast`、`findChild` 和原生信号连接。信号在 Qt 基类上，直接连接即可：

```cpp
QObject::connect(action, &QAbstractButton::clicked, &window, [] {
    // 执行业务动作。
});
```

### 简洁四角与可选标题宝石

1.1.0 已移除自行设计的四角卷曲花纹。`Panel`、`Popover`、`Dialog` 以及 `Window` 的外框都使用干净的金属边线。标题两侧的宝石默认关闭：

```cpp
panel->setTitleGemsVisible(true);  // 可选：只开启标题两侧宝石，不添加四角花纹
```

按钮、资源行、单选框等承担状态或图标作用的宝石仍保留。

### 独立窗口标题栏（1.2.0）

`Window` 默认包含 `TitleBar`，通过 `window.titleBar()` 访问。绑定目标窗口后，自动同步标题、图标和最大化/还原状态；左键拖动标题空白区调用系统移动，双击切换最大化。超长标题自动省略，工具提示保留完整标题。

```cpp
// 使用完整窗口：标题栏已经绑定，无须再次连接控制按钮。
Skybound::Window window;
window.setWindowTitle("GranCypher");
window.setWindowIcon(appIcon);
window.titleBar()->setIconVisible(true);

// 放入自己的无边框窗口：需要明确指定控制的顶层窗口。
auto title = new Skybound::TitleBar(myWindow);
title->setTargetWindow(myWindow);
myLayout->addWidget(title);
```

如果不绑定目标窗口，标题栏只发出 `minimizeRequested()`、`maximizeRequested()` 和 `closeRequested()`，不会操作宿主窗口。组件图鉴采用这种预览模式；浏览器外壳采用真实绑定模式。

`setControlsVisible(false)` 可隐藏三个控制按钮，`setIconVisible(false)` 可隐藏窗口图标。图标为空时默认不占位。它们是标准窗口内容，不会添加四角花纹。

### 标签关闭

关闭请求由宿主处理；组件不替应用销毁浏览器页面：

```cpp
QObject::connect(tabs, &QTabBar::tabCloseRequested, tabs,
                 [tabs](int index) { tabs->removeTab(index); });
```

### 滚动条

```cpp
scrollArea->setVerticalScrollBar(new Skybound::ScrollBar(Qt::Vertical));
scrollArea->setHorizontalScrollBar(new Skybound::ScrollBar(Qt::Horizontal));
```

默认采用 12 逻辑像素宽/高的轨道、至少 32 逻辑像素的滑块，移除两端箭头。普通状态青灰金属、悬停青蓝、拖动金色描边。参数位于 `src/theme.qss`。这是风格重建的样式，不是从官方客户端读取的滚动条 CSS。

### 预览状态

`Button::setPreviewState()` 用于组件图鉴固定显示某一状态。生产使用应保持 `VisualState::Automatic`，让鼠标、焦点与 `setChecked()` 决定状态。

### 浏览器集成

`examples/browser.cpp` 展示 Stats 侧栏、内容区、Journal 侧栏及底部导航，**不包含 CEF 或 WebView2**。把 `BrowserCanvas` 替换成你的浏览器宿主控件，并连接导航信号即可。浏览器内核、页面焦点、DPI 及生命周期仍由宿主工程处理。

无边框系统移动/缩放取决于目标平台的 Qt 插件。Windows Snap Layout 悬停菜单、macOS 原生红黄绿按钮及系统专属阴影没有另外实现。

## 文件与许可

- `include/SkyboundUI/SkyboundUI.h`：公开 API。
- `src/SkyboundUI.cpp`：所有矢量绘制和控件实现。
- `src/theme.qss`：原生控件、滚动条、滑块及菜单样式。
- `examples/`：可操作的图鉴和浏览器外壳示例。
- `tests/controls.cpp`：真实鼠标、键盘和信号测试。
- `docs/`：运行预览和验证记录。
- `LICENSE`：本包源代码的 MIT 许可。Qt、系统字体等外部依赖遵循其各自许可；包内没有分发字体或官方游戏美术素材。

Qt 官方文档：

- https://doc.qt.io/qt-6/stylesheet-reference.html
- https://doc.qt.io/qt-6/highdpi.html
