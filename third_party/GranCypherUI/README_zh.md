# GranCypher UI V3 · 平滑矢量分层组件库

面向所附 **1448 × 1086 浅色组件图**实现的 Qt 6 Widgets 皮肤组件库。包含可编辑、可点击的控件、CMake 工程及三个演示。不是把整张设计图贴在窗口上。

## 还原范围

这是一套参考截图重建皮肤与交互的实现，**尚不能承诺整套 UI 在任何条件下达到 100% 像素一致**。

- 覆盖组件：标题栏、书签栏、窗口边框、工具栏、弹出面板、菜单面板、地址栏各状态、按钮各状态、标签页、徽章和气泡轮廓。
- **29 套皮肤已处理为真实 RGBA**：圆角和轮廓外侧透明，白色内部填充保留；每套含填充、边框角饰、阴影三层，导出 **1× / 2× / 3×**（87 张合成 PNG、261 张独立图层 PNG）。边框、金色角饰、标签页斜边、提示气泡和图标改为连续矢量路径重绘，避免截图阈值提取产生毛边。阴影按连续轮廓重建为半透明图层。C++ 默认按阴影 → 填充 → 边框的顺序绘制。
- 用 QPainter 路径重建导航、星形、窗口和搜索图标。四种社交图标状态已重建为平滑矢量轮廓，提供透明 PNG 与 SVG。
- 文字、输入光标、勾选、单选、开关、滑块和菜单项由 Qt 重新绘制，不能保证与截图像素一致。未在原图中给出的交互状态采用同套配色补齐。
- 保留这张图的浅色主题；未自行加入暗色主题。大型空白浏览器画布是内容区域，不是 CEF 实现。
- 截图标题区域使用原图顶部横幅；该横幅只用于组件图鉴，不会出现在 `Window` 或项目中的普通控件上。
- 原图写的“28 × 28”与实际显示的按钮尺寸不一致。本实现以截图像素尺寸为基准，默认按钮外包围框为 58 × 55（包含阴影和留边），图标约 22 × 22；可通过 `setFixedSize` 调整。

需要逐像素验收时，须先锁定目标窗口尺寸、系统字体、字体渲染、Qt 版本、系统和缩放比例，并提供原始无损透明图层/矢量素材。当前 PNG 截图本身不足以恢复所有原始信息。

## 分层控制

默认可直接使用，下面的设置只用于需要单独叠加边框、隐藏背景或关闭阴影的情况：

```cpp
// SkinParts 顺序：填充、边框角饰、阴影
panel->setSkinParts({false, true, true});  // 仅边框角饰与阴影，中心完全透明
button->setSkinParts({true, true, false}); // 填充与边框，无阴影
input->setSkinParts({false, true, false}); // 透明输入框，仅边框

// 在自定义 paintEvent 中单独绘制一层
GranCypher::drawSkinLayer(painter, rect(), "toolbar", GranCypher::SkinLayer::Border);
```

`Surface`、`Button`、`LineEdit` 均提供 `setSkinParts`。默认的 `drawSkin` 会使用独立图层，QSS 控件使用同一套 RGBA 合成 PNG。不要再次对白色做色键过滤，控件本身的白色填充是有意保留的。

图层和根目录合成图尺寸完全一致，九宫格切片参数沿用 `assets/manifest.json` 中的 `caps`。用于演示图鉴的云层横幅在 `docs/atlas_header.png`，是文档插图，不属于透明皮肤。

## 构建

需要 C++17 编译器、CMake 3.21+、Qt 6.2+ 的 Widgets 开发组件。Windows 推荐 Qt 对应的 MSVC 工具链；不要混用 MinGW 和 MSVC 的 Qt 二进制。

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH="C:/Qt/6.x.x/msvc2022_64"
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Linux/macOS 将 `CMAKE_PREFIX_PATH` 换成自己的 Qt 安装目录，或在 Qt 已位于默认搜索路径时省略。Qt 为外部依赖，没有打进源代码压缩包。

运行 `grancypher-gallery` 查看实际组件，运行 `grancypher-browser` 查看无地址栏浏览器外壳，运行 `grancypher-transparency` 在白色、深色、棋盘格背景下检查所有皮肤及单独图层。Windows 多配置构建通常在 `build/Release/` 下。

Windows 部署可对生成的 EXE 运行对应 Qt 的 `windeployqt`。

## 集成

```cmake
add_subdirectory(third_party/GranCypherUI)
target_link_libraries(MyBrowser PRIVATE GranCypher::UI)
```

```cpp
#include <GranCypherUI/GranCypherUI.h>
#include <QVBoxLayout>
using namespace GranCypher;

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    install(app);                 // 注册资源、字体、调色板与基础控件样式
    Window window;
    window.setWindowTitle("GranCypher");
    window.resize(1100, 760);
    auto layout = static_cast<QVBoxLayout*>(window.contentWidget()->layout());
    auto favorite = new Button(Icon::Star);
    favorite->setKind(ButtonKind::Bookmark);
    favorite->setText("Granblue Fantasy");
    favorite->setCheckable(true);
    layout->addWidget(favorite);
    // 在 layout 中加入自己的 CEF/Qt 浏览器内容视图。
    window.show();
    return app.exec();
}
```

不要同时把 Qlementine 或另一套全局主题叠到本组件库上，否则背景、间距和状态颜色可能被覆盖。本库独立使用 Qt Widgets，不依赖 Qlementine。

## 组件 API

| 类 / API | 用途 | 交互 / 状态 |
|---|---|---|
| `Surface` | 标题栏、两种书签栏、工具栏、弹出框、菜单框、窗口、提示、徽章 | `setKind(SurfaceKind)`；容器可添加 Qt 布局 |
| `Button` | 图标、书签、关闭、新标签、社交按钮 | 原生 `clicked/toggled`；鼠标、空格键、Tab 聚焦；禁用/悬停/按下/选中 |
| `LineEdit` | 地址栏 / 搜索 / 输入 | 真正的 `QLineEdit`；选择、复制、粘贴、中文输入法由 Qt 提供 |
| `Switch` | 开关 | 原生 `QAbstractButton` 的 `toggled(bool)` |
| `TabBar` | 标签栏 | 真正的 `QTabBar`；切换、关闭请求、滚动、可启用原生拖动重排 |
| `Window` | 无边框窗口外壳 | 标题栏系统拖动、双击最大化/还原、窗口按钮、边缘系统缩放 |
| `install(app)` | 统一资源与浅色主题 | QComboBox / QCheckBox / QRadioButton / QSlider / QProgressBar / QMenu / QToolTip |
| `drawSkin` / `drawIcon` | 自定义绘制扩展入口 | 可在自定义控件中调用 |

`Button::setPreviewState` 和 `LineEdit::setPreviewState` 用于图鉴固定展示状态；生产组件保留 `State::Automatic`。`Button::setKind` 不会自动设置文本或业务行为，仍通过 Qt 原生信号绑定逻辑。

`TabBar` 的关闭请求需要宿主处理：

```cpp
QObject::connect(tabs, &QTabBar::tabCloseRequested,
                 tabs, [tabs](int index) { tabs->removeTab(index); });
```

`Window` 系统移动和缩放调用由平台插件支持；无边框系统菜单、平台专属阴影、Windows Snap Layout 悬停菜单、macOS 原生红黄绿按钮没有额外实现。嵌入 CEF 时还需要处理宿主视图的焦点、DPI 和生命周期。

## 文件

- `include/GranCypherUI/GranCypherUI.h`：公开 API。
- `src/GranCypherUI.cpp`：九宫格、图标、交互控件和窗口实现。
- `assets/`：29 套合成 RGBA 皮肤，每套 1×/2×/3×，以及透明图标、基础主题、坐标清单。
- `assets/layers/`：每张皮肤各自的 `_fill.png`、`_border.png`、`_shadow.png` 及 `@2x`、`@3x`，共 261 张。
- `assets/svg/`：可编辑的连续矢量轮廓、角饰、渐变和图标源文件。
- `tools/audit_edges.py`：87 张填充蒙版的连通性、空洞与边缘覆盖单调性检查。
- `docs/edge-comparison.png`：修复前后边缘放大对比。
- `docs/edge-audit.json`：逐张边缘检查记录。
- `docs/transparency-150pct.png`：150% DPI 下的实际 C++ 渲染。
- `examples/transparency.cpp`：三背景分层验收程序，含可操作的实际 Qt 控件。
- `tests/alpha.cpp`：29 套皮肤、87 图层、4 图标及运行时合成的透明度检查。
- `docs/transparency-preview.png`：实际 C++ 程序生成的分层验收预览。
- `docs/alpha-audit.json`：每张皮肤的完全透明、半透明、不透明像素数。
- `examples/gallery.cpp`：实际组件图鉴，不使用整图覆盖控件。
- `examples/browser.cpp`：无地址栏外壳示例，不含浏览器内核。
- `tests/smoke.cpp`：按钮禁用/切换、输入编辑、开关、标签及资源渲染检查。
- `docs/reference.png`：所附原图，便于对照。
- `docs/VALIDATION.md`：本次实际验证情况。
- `tools/extract_assets.py`：以参考图重新提取素材，需要 Python、Pillow、NumPy、SciPy、CairoSVG。附带的勾选与关闭图标已在资源目录，无须运行提取脚本即可构建。

Qt 使用逻辑像素绘制；在高 DPI 屏幕上自动缩放。默认渲染按设备 DPI 选择 1×/2×/3× 素材并启用平滑插值，九宫格切片以逻辑像素计算。更大倍率或其他渲染引擎可使用 `assets/svg/` 中的矢量源文件。字体优先微软雅黑，其他平台由 Qt 回退到已安装字体。为保证跨平台字体一致，需要自行提供具有合法分发权限的同一字体。

紧凑输入框可调用 `LineEdit::setCompact(true)`；空心星形图标使用 `Icon::StarOutline`。

如果需要安装后通过 `find_package` 引用：

```sh
cmake --install build --prefix /path/to/install
```

```cmake
find_package(GranCypherUI CONFIG REQUIRED)
target_link_libraries(MyBrowser PRIVATE GranCypher::UI)
```

V3 为消除截图分离产生的毛刺，重绘了边框、角饰和图标，并使用参考图配色重建渐变。因此细节不与原截图逐像素相同；这版优先保证可复用的平滑轮廓。

Qt 官方样式与控件文档：https://doc.qt.io/qt-6/qtwidgets-index.html 。
