# 悬浮书签模式功能对照

核对日期：2026-11-06。范围：旧版 `D:/GranblueBrowser/src/GranblueBrowser/FloatingBookmarkWindow.cs`、新版 `grancypher/host/floating_bookmarks.{h,cc}`，以及双方主窗口的装配代码。以下是源码核对结果，并非所有边界场景均已实机复现。

后续按用户要求完成下列功能对齐，保留新版悬浮栏的配色、形状、透明度及绘制风格。下方“功能差异”表是修复前的审查记录，不代表当前行为。书签默认文件夹图案的修正属于用户单独要求的图标替换。

## 已完成的功能对齐

- 确认旧版的 `BookmarkFloatDisplay` 默认值为 `Icons`；新版继续沿用该默认值，并补上设置页遗漏的“紧凑（悬停展开）／完整”选项。紧凑模式不受完整模式的显示图标开关影响，移入横向展开，移出 150ms 后收起，菜单打开期间保持展开。
- 悬浮栏支持拖动排序和从管理器、侧栏、顶部／底部书签栏拖入固定；遵守允许排序开关。排序只改变平面列表顺序和固定状态，不修改文件夹归属；落在背景／固定工具行上时插入第一条可见书签之前。
- 吸附拖动保留吸附，只改变纵向偏移；自由拖动写回旧版使用的物理像素偏移。恢复吸附／自由位置时保留既有偏移，屏幕边界约束与旧版一致。
- 左侧紧凑模式固定左缘并向右展开；翻边始终按展开宽度判断。两边都不足时选择空间较大一侧，缩放过程中锁定当前侧边。
- 主窗口高度改变时重新计算行数和溢出；左侧完整模式的外侧握柄向左拖动增宽；宽度保存前除以书签缩放，重载不再重复放大。
- 悬浮栏置顶状态随主窗口设置更新；恢复条目、把手和宽度握柄的工具提示。
- 发布按主窗口隔离的停靠占用区，扩展气泡和扩展独立弹窗接入位置避让。占用区改变时重算，撤去后恢复原锚点；保留新版扩展侧边面板位于主窗口内部的既有架构。

### 验证

- `harness/build_and_test.sh`：258 项通过，新增固定排序、文件夹归属、紧凑左侧展开、稳定翻边、两侧空间不足、锁边及负坐标屏幕约束用例。
- `harness/tools/probe_floating_bookmarks_parity.py`：实际 Qt 控件 18 项检查，覆盖紧凑展开／收起、菜单保持展开、窗口缩放容量、吸附、1.5 倍书签缩放宽度写回、拖入事件、排序归属、开关和置顶。
- `harness/tools/probe_bookmark_dock_span.py`：真实 Qt 对象验证左右避让、实时占用区变化、锚点恢复、自动翻边及不同主窗口之间的隔离。
- 实际鼠标驱动的 `probe_bookmark_drag.py` 在当前环境被 `SetCursorPos blocked` 中断；该结果不代表拖放逻辑失败，但不计为原生跨窗口鼠标拖放实测通过。

## 已有的共同功能

- 图标／完整两种形态；图标态悬停展开，离开约 150ms 后收起。
- 菜单打开期间保持展开；点击书签导航，文件夹展开菜单。
- 书签总入口、收藏当前页、超出容量时的更多书签入口。
- 书签右键编辑、替换网址、隐藏和删除；新版另外增加弹窗／新窗口打开。
- 左／右／侧栏对侧停靠；自由位置跟随主窗口移动；偏移、完整宽度保存。
- 显示图标开关、书签缩放、表面透明度、顶部／底部拖动把手。
- 同样依据 ShowInSidebar 选取条目，包含被单独标为显示的子文件夹书签。
- 图标态收起宽度固定为 44×书签缩放；旧版也没有读取拖动时写入的 IconWidth，这项不是新版独有缺陷。

## 功能差异

| 项目 | 旧版行为 | 修复前的新版行为／影响 | 证据入口 |
| --- | --- | --- | --- |
| 悬浮栏内拖动排序 | 按 BookmarkDragReorderEnabled 启用拖放，落点决定前后顺序，并保存 | 没有书签行的拖拽、接收或排序事件，该设置对此控件无效 | 旧 CreateRow / DropOnRowAsync；新 mouseMoveEvent / mouseReleaseEvent |
| 从其他书签区域拖入固定 | 接收书签 ID，设为显示在侧边栏；落在行上可插入排序 | 没有 setAcceptDrops 或 drag/drop 处理，无法接收 | 旧 OnDrop / DropOnRowAsync；新构造函数及头文件 |
| 吸附时拖动把手 | 保持吸附，只调整纵向偏移并限制在主窗口高度内 | BeginDrag 立即把 Docked 改为 false；一次拖动就变成自由悬浮 | 旧 Handle_OnPointerMoved；新 BeginDrag / EndDrag |
| 左侧图标态展开方向 | 左侧图标模式固定收起态左缘，向右展开，避免越出屏幕 | 用 owner.left - 当前宽度定位，展开时向左扩展 | 旧 PositionAndResize 的 leftOpensRight；新 RepositionInternal |
| 自动翻边稳定性 | 收起时也按展开宽度评估，悬停前后使用一致侧边；两侧均放不下时按策略选较宽一侧 | 按当前宽度评估，仅另一侧完整放得下时翻边；展开时可能换边 | 旧 ChooseDockSide；新 RepositionInternal |
| 屏幕边界保护 | 自由悬浮会约束横向可达范围；所有模式纵向限制在工作区，吸附时还限制在主窗口高度内 | 明确不夹回工作区，横纵方向都可以拖出；恢复保存偏移后也可能不可达 | 旧 PositionAndResize；新 RepositionInternal / EndDrag |
| 主窗口改高度后的条目容量 | DidSizeChange 调用 RefreshBookmarks，重算可见条目和更多入口 | WindowFollower 只调 Reposition(false)，不重算行；直到其他 Reload 触发才更新 | 旧 Owner_OnChanged；新 qt_main 的 floating_follower / BuildRows |
| 左侧完整态宽度拖动 | 调整握柄位于外侧左缘，向左拖增加宽度 | 握柄和命中区域固定右缘，始终向右拖增加宽度 | 旧 PositionAndResize / ResizeGrip_OnPointerMoved；新 mousePressEvent / UpdateResize |
| 非 100% 书签缩放下保存宽度 | 写回前除以 BookmarkScale，再在读取时乘缩放 | UpdateResize 写入已经缩放的控件宽度，RestingWidth 又乘一次缩放，拖动和重载时可能跳宽 | 旧 ResizeGrip_OnPointerMoved；新 UpdateResize / RestingWidth |
| 置顶状态 | 跟随 WindowAlwaysOnTop；主窗口切换时同步更新 | 构造时始终 WindowStaysOnTopHint，没有按该设置切换 | 旧 SetAlwaysOnTop / RefreshAppearance 和 MainWindow.RefreshFunctionButtons；新构造函数及 qt_main 装配 |
| 条目和握柄提示 | 各行有标题提示，宽度握柄有调整宽度提示 | 未给悬浮行设置 tooltip，长标题截断后没有悬停全文提示 | 旧 CreateRow / 构造函数；新 paintEvent / mouseMoveEvent |
| 与扩展停靠弹窗避让 | 向 BrowserPopupService 上报书签占用区，辅助扩展弹窗定位避让 | 没有对应占用区上报，不能依赖旧版的协同定位行为 | 旧 PositionAndResize / SetBookmarkDockSpan；新版无同类接口 |

## 原建议修复顺序（现已实施）

1. 恢复拖放排序和拖入固定；吸附把手保持吸附；主窗口缩小时重算容量。
2. 修正缩放宽度写回、左侧展开锚点、自动翻边与屏幕边界约束。
3. 对齐置顶设置、条目提示及扩展弹窗避让。

左侧完整模式只调整握柄的交互边及内容让位，沿用新版的握柄画法和样式。
