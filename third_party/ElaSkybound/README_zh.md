# ElaSkybound 1.2.0

在真实 ElaWidgetTools 源码上制作的 Skybound 风格分支，使用 C++17 和 Qt 6 Widgets。
沿用 Ela 的窗口与组件接口，统一为象牙白、天空青蓝和简洁金属边框。

这是一套可编译的组件库源码及交互示例，不包含游戏内素材，也不包含浏览器内核。

## 已修改内容

- **Dawn 浅色主题**：象牙白控件底色、青蓝主按钮、蓝灰文字、淡冰蓝标题栏底色。
- **Dusk 深色主题**：深海蓝面板、银青文字与低亮度金属边框。
- **标题栏**：直接修改 `ElaAppBar` 绘制，保留 Ela 的最小化、最大化/还原、关闭、置顶及拖动实现。
- **按钮**：轻渐变、双层细边框、焦点框、选中态与禁用态；保留 `ElaPushButton` API，补充图标绘制。
- **标签页**：保留 Ela 的曲线轮廓、拖动与关闭机制，增加浅色实底和细边框。
- **滚动条**：沿用 Ela 的几何与展开动画，修改滑块渐变和边框，静止时宽度 4 逻辑像素，展开时更易操作。
- **菜单、输入框、下拉框、开关、勾选框、单选框、列表等**：通过 Ela 原生主题颜色接口统一配色。
- **进度条**：青蓝渐变，修复当前 Qt 6 路径下的轨道绘制，以及非零最小值时的进度比例计算。
- **新增 `ElaSkybound::Panel`**：细边框内嵌面板，可带标题；四角无花纹。
- **稳定性补充**：修复菜单打开时退出程序的样式生命周期问题，并尊重窗口关闭事件的取消结果。
- **构建**：去除上游写死的 Qt 路径与自动构建原示例，提供可作为子目录接入的静态目标。

## 环境

- CMake 3.21+，支持 C++17 的编译器。
- Qt 6 Widgets，**必须安装与 Qt 版本完全匹配的 private headers**；Ela 的标签页等内部使用 Qt 私有接口。
- 本包实际验证版本为 Qt 6.4.2。Windows 建议先使用上游推荐的 Qt 6.6.2/6.6.3 工具链；这些版本未在此环境实测。
- Ubuntu 依赖示例：`cmake ninja-build qt6-base-dev qt6-base-private-dev fonts-noto-cjk`。
- Windows 用 Qt Creator 打开本目录的 CMakeLists.txt，选择已安装的 Qt Kit。
- 字体优先微软雅黑；其他平台自动回退到已安装的 Noto Sans CJK SC 或 Segoe UI。没有打包微软雅黑字体文件。

## 编译与运行

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure
```

单配置构建运行：

```sh
./build/ElaSkyboundDemo
./build/ElaSkyboundDemo --dark
./build/ElaSkyboundDemo --browser
```

Windows 多配置构建的程序一般在 `build/Release/ElaSkyboundDemo.exe`。
默认打开组件总览；`--browser` 打开没有地址栏的紧凑浏览器外壳。
组件总览展示标题栏、按钮、标签页、输入框、下拉框、勾选框、单选框、开关、滑块、进度条、列表、滚动条、菜单和对话框。
示例里的浏览器工具按钮为接入入口，中央是浏览器控件占位区域，不执行网页浏览。

## 在现有工程接入

```cmake
set(ELASKYBOUND_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ELASKYBOUND_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/ElaSkybound)
target_link_libraries(YourApplication PRIVATE Skybound::Ela)
```

```cpp
#include <QApplication>
#include "ElaSkybound.h"
#include "ElaWindow.h"
#include "ElaPushButton.h"

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    // 初始化主题必须放在创建 Ela 控件之前，以正确初始化缓存颜色。
    ElaSkybound::install(app, ElaSkybound::Mode::Dawn);
    ElaWindow window;
    window.setWindowTitle("Grancypher");
    window.setAppBarHeight(44);
    window.setWindowButtonFlags(ElaAppBarType::MinimizeButtonHint |
                               ElaAppBarType::MaximizeButtonHint |
                               ElaAppBarType::CloseButtonHint);
    window.show();
    return app.exec();
}
```

切换主题：

```cpp
ElaSkybound::setMode(ElaSkybound::Mode::Dusk);
```

将任意 `ElaPushButton` 设为青蓝主按钮：

```cpp
button->setProperty("skyboundPrimary", true);
button->update();
```

仍使用 `clicked`、`toggled`、`currentChanged`、`valueChanged` 等原有信号。
不叠加全局 QSS。不要在同一程序中同时链接另一份 ElaWidgetTools，避免重复符号和资源。
本包使用 `ELAWIDGETTOOLS_STATIC` 处理 Windows 静态链接的导入导出；应用仍需按自己的 Qt 授权和部署方式处理 Qt 运行库。

## 文件

- `vendor/ElaWidgetTools/`：完整上游组件库源码及资源，含本次修改。
- `include/ElaSkybound.h`、`src/ElaSkybound.cpp`：主题入口与面板。
- `examples/main.cpp`：可运行的组件总览及浏览器外壳示例。
- `tests/controls.cpp`：鼠标、键盘、窗口状态及高 DPI 绘制检查。
- `patches/skybound.patch`：相对于固定上游版本的源码差异。
- `docs/UPSTREAM.md`：来源和修改范围。
- `docs/VALIDATION.md`：实际验证记录与边界。
- `docs/` 中的 PNG：真实程序运行截图。

## 来源与许可

上游：<https://github.com/Liniyous/ElaWidgetTools>
固定提交：`aae58f5d0d98e05eabe10c263aa7da5f2491d702`。
上游 MIT 许可保留在 `vendor/ELA_LICENSE`，本项目新增代码许可见根目录 `LICENSE`。
这不是 Ela 官方发布版本，也不是 GBF 官方 UI 资源包。

## 1.1 标题栏调整
去除顶部金线，减弱渐变，标题改为 Grancypher，增加左侧留白，统一窗口按钮尺寸，并将置顶与窗口控制区分隔。

## 1.2 窗体轮廓
标题、图标及按钮通过上下等量弹性空间垂直居中；增加置顶的透明边框绘制层，保证四边连续。普通窗口采用 8px 抗锯齿圆角和透明背景，标题栏同步裁切。客户区底部保留 8px，避免不透明内容覆盖圆角；最大化/全屏取消外框与圆角留白。
