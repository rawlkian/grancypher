# 实际验证记录

日期：2026-10-27。

## 1.2.0 独立标题栏

新增可独立使用的 `TitleBar`，`Window` 默认组合使用它。验证标题与图标同步、最小化、最大化/还原、双击最大化、关闭、未绑定时仅发出请求信号，以及绑定目标销毁后的安全性。系统拖动由平台插件提供，offscreen 环境无法验证真实桌面移动。

## 1.1.0 外观调整

移除全部自行设计的四角花纹，面板标题两侧宝石默认关闭，保留无花纹的金属边线。窗口标题前的装饰宝石也已移除。没有宣称补画出了官方角饰。

重新构建、运行现有交互测试，并重新生成图鉴、浏览器外壳、弹窗和 150% DPI 预览。

## 环境

Linux x86_64，GCC 13.3，Qt 6.4.2，CMake 3.28.3，Release / C++17。

## 已验证

- 静态库、组件图鉴、浏览器外壳示例编译和链接通过。
- 自定义控件的 Qt 元对象和 `qobject_cast` 可用。
- 按钮鼠标点击、空格键激活、可选中状态与禁用行为。
- 输入框键盘输入、全选及替换。
- 开关点击、复选框指示区域点击和单选按钮互斥。
- 下拉框键盘切换选项。
- 标签页切换；关闭信号的目标索引；拖动排序后关闭请求仍指向正确标签。
- 原生滚动条键盘移动及鼠标拖动滑块，数值确实发生变化。
- 临时浮层 Escape 关闭；真正 QDialog 的 Escape/rejected 行为。
- 五种按钮状态在 100%、150%、200%、300% DPI 的绘制，以及外部角落 Alpha 为 0。
- CMake 安装规则导出静态库、头文件与包配置。
- 在独立消费项目中通过 `find_package(SkyboundUI CONFIG REQUIRED)` 编译、链接并运行；嵌入的主题资源与 Qt 元对象可用。
- 查看实际运行截图，修正 Stats/Resources 侧栏宽度、长资源标签、复选框/单选框文字裁切及下拉箭头。

## 实际程序运行图

- `gallery.png`：1420 × 1166 组件图鉴。
- `browser.png`：1340 × 940 浏览器外壳示例。
- `popup.png`：400 × 240 弹出面板。
- `titlebar.png`：独立标题栏。
- `gallery_150pct.png`：150% DPI 的图鉴。

这些图均由交付的 C++ 示例通过 `QWidget::grab()` 生成，没有使用图片生成器，也没有用整屏截图覆盖控件。

## 复现

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 4
ctest --test-dir build --output-on-failure
QT_QPA_PLATFORM=offscreen ./build/skybound-gallery --screenshot gallery.png
QT_QPA_PLATFORM=offscreen ./build/skybound-browser --screenshot browser.png
QT_QPA_PLATFORM=offscreen ./build/skybound-gallery --popup --screenshot popup.png
QT_QPA_PLATFORM=offscreen ./build/skybound-gallery --titlebar --screenshot titlebar.png
QT_QPA_PLATFORM=offscreen QT_SCALE_FACTOR=1.5 ./build/skybound-gallery --screenshot gallery_150pct.png
```

## 尚未覆盖

- 未在 Windows/macOS 原生桌面运行，未生成 Windows EXE。
- offscreen 插件不支持真实系统窗口拖动、系统弹出窗口抓取和合成器阴影；相关平台行为需要在目标系统验证。
- 浏览器演示没有接入 CEF/WebView2，也没有游戏自动化或网络接口。
- 未进行屏幕阅读器认证、RTL 全面适配或不同系统字体的像素一致性认证。
- 这是参考 GBF Steam 风格重新设计的 UI，不是官方客户端素材的完整重制或逐像素复制。
