# 实际验证记录

日期：2026-10-27。

## 已完成

- Linux x86_64、GCC 13.3、Qt 6.8.3、CMake 4.4、C++17，Release 构建。
- 静态库 `GranCypherUI`、组件图鉴 `grancypher-gallery`、窗口示例 `grancypher-browser` 均编译和链接通过。
- CTest：`widgets`、`alpha_layers`，2/2 测试通过。`widgets` 覆盖按钮点击与切换、禁用按钮禁止点击、五态渲染、文本编辑与替换、开关切换、标签切换与删除、内容容器和九种面板渲染。
- Qt offscreen 实际运行截图：`live-gallery.png`、`live-browser.png`、`transparency-preview.png`，均由对应 C++ 演示生成。
- 逐项查看实际渲染，修正窗口微型按钮、书签文字颜色、分组标题、紧凑输入框、下拉箭头和标题栏内容边距。
- 素材提取脚本在独立目录重复执行，产出的 PNG 与交付皮肤逐字节一致。
- CMake 安装规则可输出静态库、公开头文件、导出目标和包配置。

## V3 平滑处理验证

- 29 张合成皮肤均同时包含完全透明、半透明、不透明像素。
- 261 张独立图层（29 套 × 三层 × 三种密度）均已嵌入 Qt 资源；填充中心不透明，边框层中心透明，阴影最大 Alpha 小于 100/255。
- 实际 C++ 九宫格逐层绘制与交付合成 PNG 的1×、2×、3× 原生密度的预乘 Alpha 像素比较：所有通道最大误差 ≤ 3/255。
- 4 种社交图标均已矢量重绘，提供 1×/2×/3× 透明 PNG 与可编辑 SVG。
- 真实 Qt 按钮、输入框、开关、社交按钮在白色、深色、棋盘格三背景下并排实际渲染。
- 无边框主窗口、原生 Qt 菜单及工具提示接入透明窗口属性；平台专属窗口行为仍需在目标系统验收。
- 填充、边框角饰、阴影可在代码中独立控制；不是仅修改 PNG 文件扩展名。

- 87 张填充蒙版（29 套 × 三种密度）的连通性、行内孔洞及左右轮廓 Alpha 单调性检查通过。
- 圆角、斜边、气泡尾部和金色角饰由连续 SVG 路径生成，不再使用像素阈值抠边。
- 下采样使用预乘 Alpha 的面积采样，避免锐化振铃；运行时启用平滑纹理插值。
- 增加 150% DPI 实际渲染预览，以及修复前后边缘放大对比。

边框、角饰、图标和渐变经过重建以确保干净的连续轮廓，与原截图的细节存在差异。阴影和外轮廓 Alpha 是按截图重建；单张已合成截图无法唯一恢复原设计文件的 Alpha。

## 尚未验证 / 不应据此作出的结论

- 未在 Windows、macOS 的原生桌面上运行；包内不是 Windows EXE。
- offscreen 验证不等于验证真实窗口管理器的系统拖动、缩放、最大化、输入法和可访问性表现。
- 尚未与 CEF、Qlementine、原有 Grancypher 工程整合。
- 没有做跨系统、跨字体、跨 DPI 的像素一致性认证；不宣称“100% 还原”。
- 输入控件、图标和文字有重绘；皮肤中心区域会拉伸；半透明阴影和轮廓重建后与未知的原始设计图层仍可能有差异。

## 复现

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/Qt/6.x/gcc_64 -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 4
ctest --test-dir build --output-on-failure
QT_QPA_PLATFORM=offscreen ./build/grancypher-gallery --screenshot gallery.png
QT_QPA_PLATFORM=offscreen ./build/grancypher-browser --screenshot browser.png
QT_QPA_PLATFORM=offscreen ./build/grancypher-transparency --screenshot transparency.png
```

Windows 可直接运行演示程序，通过系统截图核对。参考图位于 `reference.png`。截图只作为对照，不作为应用的整屏背景。
