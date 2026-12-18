# 工作区界面合同

## 范围与所有权

`MainWindow` 拥有文档区周围的工作区外壳：命令工具栏、工具盘、工具选项面板、状态栏和起始页。`SidebarWorkspace` 拥有面板列、列内分组以及为每个分组充当标题的标签条。`apply_theme` 拥有应用调色板和样式表，`themed_icon` 拥有全部图标。

外壳只为已有命令增加入口。工具栏按钮、起始页按钮和工具盘按钮触发的 `QAction` 与菜单栏、原版快捷键配置触发的是同一个，因此命令标识、可用性规则、快捷键绑定和文档行为都与菜单命令一致。

```text
+--------------------------------------------------------------------------+
| 工具栏：文件 | 撤销 | 胶片导航 | 缩放 | 显示检查 | 面板                  |
+-----------+--------------------------------------------+-----------------+
| 工具盘    |                                            | 颜色面板        |
|           |   文档标签页／起始页                       | 色指定表        |
+-----------+                                            +-----------------+
| 工具选项  |                                            | 图层／平面      |
|           |                                            |                 |
+-----------+--------------------------------------------+-----------------+
| 状态栏：消息                              画稿尺寸、dpi、倍率 | 当前工具 |
+--------------------------------------------------------------------------+
```

## 接口

```cpp
// theme.hpp
void apply_theme(QApplication &app);

// icons.hpp
QIcon themed_icon(const QString &name);
QIcon tool_icon(const QString &mnemonic);   // "BKT "、"SLRC" 等
QIcon panel_icon(const QString &panel);     // "WINDOW_LAYER" 等

// workspace_chrome.hpp
struct ToolPresentation { const char *tag; const char *name; const char *hint; int group; };
std::span<const ToolPresentation> tool_presentations();
const ToolPresentation *tool_presentation(const QString &tag);
class FlowLayout;   // 工具盘使用的换行布局
class StartPage;    // 没有任何文档视图时显示

// sidebar_workspace.hpp
void SidebarWorkspace::register_panel(QString id, QDockWidget *panel, bool open, QString default_column,
                                      Qt::DockWidgetArea side, int default_height = 240);
```

`main()` 在构造 `QApplication` 之后、创建 `MainWindow` 之前调用一次 `apply_theme`。主题选用 Fusion 控件样式和不带色相的灰色调色板，画稿周围的界面因此不带色偏。未应用主题而创建的 `MainWindow` 保留平台样式；合同测试在这种配置下运行。

`themed_icon` 返回的图标由引擎按请求的尺寸和设备像素比，在 24×24 网格上绘制路径程序。引擎在普通状态读取 `QPalette::ButtonText`，在按钮选中时读取 `QPalette::HighlightedText`，其余情况读取禁用态的 `ButtonText`。未登记的名称返回空图标。

## 工具盘

工具盘把 34 个工具入口列为图标按钮，每个 32×32 像素。`tool_presentations()` 固定它们的顺序，并把每个工具归入六个分组之一：选择、视图与移动、描画、填充、线条修正、几何与文本。一条 1 像素分隔线让每个分组从新的一行开始。

每个按钮是一个 `QToolButton`，其默认 action 可选中，并在 `QAction::data()` 中携带四字符助记符。触发 action 会调用 `MainWindow::select_tool`。工具提示显示工具名称、当前 `ShortcutProfile` 中绑定到该工具的按键以及一行说明；导入快捷键配置后，`MainWindow::apply_shortcuts` 重建工具提示。

`FlowLayout` 从左到右摆放按钮，并在列边缘换行。工具盘高度等于 `heightForWidth(列宽)`：220 像素宽的列每行显示六个按钮，收窄到 84 像素的列每行显示两个，与原版浮动工具盘的比例一致。

在原版配置中共用按键的工具（`Y`、`I`、`J`、`L`、`N`）仍是各自独立的按钮。在画布上按下共用按键时，按 `factory_tools` 的顺序在这些工具之间循环。

## 工具选项

工具选项面板是一个名为 `tool-options-tabs` 的 `QTabWidget`，其标签栏隐藏。`select_tool` 选中当前工具对应的页面，并把面板标题设为 `工具选项 · <工具名称>`。折线、渐变和印章的页面位于内嵌的 `ExtendedToolOptions` 控件中，该控件的标签栏同样隐藏；`ExtendedToolOptions::set_active_tool` 在三者之间切换。

`tool-options-tabs` 内的页面顺序属于合同，因为 `select_tool` 按索引定位固定页面。

## 点列、批处理与模态工具

| 工具 | 生产交互 | 选项与持久化 | 历史与取消 |
| --- | --- | --- | --- |
| `ABEF` | 每次左键按下捕获一个点和来源 Color64；移动与松开不追加点。Enter 通过 `AirbrushEffectToolSession` 确认至少两个样本；`V` 选择工具。 | 追加页通过 native PFF 编辑 `Tool/AirBrushEffectTool/EffectSizeMm`（0.1–20.0）与 `EffectSizePx`（1–200）。确认时读取当前 provider 和 `PrefInfo/UseMmForTool`；载入不改写原值。 | 光栅发生变化时发布一条历史。Escape 移除一个点／颜色对，仅剩一点时取消；切换工具丢弃暂存点。过期目标在发布前拒绝。 |
| `TRNS` | 追加页打开现有缩放或旋转命令编辑器；单独选择工具保持文档不变。编辑器接受手柄拖动、中心点移动及数值修改。 | 变换几何是模态状态；`TransformDlg` 保存编辑器位置，没有私有 Transform 工具 PFF 记录。 | 没有移动的按下／松开不生成变换记录。松开使用最后处理的移动结果。确认物化会话复合历史；Escape 或取消恢复捕获。 |
| `BFIL` | 选择工具显示 Batch 面板与共享 Bucket 选项。仅当可见 Batch 面板当前步骤为连续填充时，左键按下向当前行记录文档 X/Y、当前 Color64 与 Done。移动／松开不记录，也不推进行。 | Bucket 双 bank 和选项命令共用 BKT provider。Batch 行表选择运行时 `current_row`；步骤设置编辑行、四个公共执行标志和 18 类目标规则。BatchSet PFF 保存持久字段；当前行只属运行时。 | 录点只改偏好；Escape 不撤销已录行。取消步骤设置丢弃草稿。“应用到画稿”调用既有核心；存在合格目标时记录一条历史，包括结果不变的情况。 |
| `FRMV` | 选择合法 Origin/Camera 平面后触发工具，打开可操作画布的编辑器。画框内部拖动平移；Camera 角点缩放，外部拖动旋转，Shift 把角度增量向零截断到 45° 倍数。位置、Camera 缩放／角度和五个对齐预设调用 Document 核心。 | Origin 位置属于 BaseInfo；Camera 参数属于 CEL 平面。没有私有 FRMV PFF 设置或默认快捷键。 | Begin 标记画框 dirty；松开仅结束拖动。确认增加一条 Frame 历史，即使无变化。取消应用核心投影备份，不加历史并保留 dirty。 |
| `VPMV` | 选择 VanishingPoint 平面后触发工具打开编辑器。空白处按下在少于十点时新增，拖动已有点移动，Alt 命中删除。核心接收投影后的整数中心，执行半开 8×8 命中测试。 | 角度间隔、COLORREF、不透明度和点记录属于 CEL。`TanishingPointDlg` 保存编辑器位置，没有私有 VPMV PFF 记录或默认快捷键。 | Begin 物化参数并标记 dirty；松开保持编辑器活动。确认记录一条完整参数历史；取消恢复有效参数，不加历史并保留 dirty。 |

四个追加选项页使用 `setCurrentWidget`，BFIL 使用已有 Bucket 页。当前平面不兼容时，画框和消失点工具 action 及编辑器按钮禁用。模态控制器持有文档，阻断竞争应用输入，并在关闭或失败时通过核心释放所有权。FRMV/VPMV 属于临时工具作用域；退出编辑器时恢复先前工具、工具盘选中状态和选项页。

ABEF 接受核心的普通、标记、可见、同 DPI 32/64 位光栅子集。FRMV/VPMV 只接受各自普通 typed owner 与 plane；ABEF、BFIL 和几何编辑器的指针路径要求整数滚动且可表示的原生视图，分数滚动或越界投影拒绝。TRNS 保留浮动变换核心的本地 General、普通、同 DPI 32/64 位 payload 准入。BFIL 保留核心的 family／target 规则，当前选区不作为填充 mask。

## 工具栏

工具栏 `main-toolbar` 固定在菜单栏下方。`VIEW_TOOLBAR` 显示或隐藏它，并把选择保存到 `Data/CelView/CelView`。

| 分区 | 条目 |
| --- | --- |
| 文件 | `FILE_NEW_CEL`、`FILE_OPEN_CEL`、`OPEN_SEQUENCE`、`FILE_SAVE`、`FILE_SAVE_ALL` |
| 历史 | `EDIT_UNDO`、`EDIT_REDO` |
| 胶片导航 | `CEL_FIRSTCEL`、`CEL_PREVCEL`、位置按钮、`CEL_NEXTCEL`、`CEL_LASTCEL` |
| 缩放 | `VIEW_ZOOMOUT`、倍率按钮、`VIEW_ZOOMIN`、`VIEW_WHOLE`、`VIEW_DEFAULT` |
| 显示检查 | `VIEW_TRANSPARENT`、`VIEW_COLORCHECK`、`VIEW_GRID`、`VIEW_GUIDE`、`VIEW_MEASURE` |
| 面板 | `WINDOW_SUBPALETTE`、`WINDOW_LIGHTTABLE`、`WINDOW_BROWSER`，以及位于右端的 `WORKSPACE_HIDE_PANELS` |

位置按钮 `toolbar-cel` 显示已打开胶片文件夹的“当前张／总张数”，点击后显示浏览器面板。倍率按钮 `toolbar-zoom` 显示当前画布的倍率，并打开一个包含 `VIEW_WHOLE`、`VIEW_DEFAULT` 以及 12.5、25、50、100、200、400、800、1600 百分比预设的菜单；选择预设会调用 `Canvas::set_zoom`。

`MainWindow::update_context` 每次运行时都通过 `refresh_chrome` 刷新这两个按钮、状态栏和起始页。

## 状态栏与起始页

状态栏左侧保留临时消息。右侧有两个常驻标签：`status-document` 显示当前画布的像素尺寸、分辨率和倍率，`status-tool` 显示当前工具的名称。

`MainWindow` 不持有任何文档视图（包括已分离的视图）时，`StartPage` 覆盖文档区。它以按钮形式提供 `OPEN_SEQUENCE`、`FILE_OPEN_CEL`、`FILE_NEW_CEL` 和 `FILE_OPEN_CHART`，并列出 `RecentFiles` 中最多八个条目；点击最近文件条目会调用 `MainWindow::open_file`。添加第一个视图时起始页隐藏，关闭最后一个视图时重新出现。

## 面板外壳

每个侧栏分组只用一行 24 像素的外壳：折叠按钮、标签条 `sidebar-panel-tabs` 和菜单按钮 `sidebar-group-menu`。标签条既是面板标题，也是重新分组时的拖动源。菜单按钮打开该分组当前面板的命令菜单。

`register_panel` 仍把 `sidebar-panel-header` 控件安装为 dock 的标题栏。该控件报告的尺寸提示为零、高度为零，`QDockWidget` 因此不为它保留标题行；它继续作为程序化的拖动源。

处于图标模式的列为每个面板显示一个 `sidebar-icon-<panel>` 按钮，图标来自 `panel_icon`。

`setup_sidebar` 以 272 像素的默认分组高度登记工具盘，用于容纳按组排列的工具。其他面板从 240 像素开始。已保存的工作区布局会覆盖这两个值。

## 菜单栏

菜单栏依次列出文件、编辑、选择、图层、图像、胶片、摄影表、色指定表、灯箱、滤镜、视图、工具选项、窗口和帮助。图层、图像和胶片三个菜单共同承载原版“赛璐珞”菜单的命令，因此顺序与原版菜单栏一致。每个菜单内用分隔线把相关命令归组，最近文件子菜单位于 `FILE_CLOSE` 之前。

## 限制与非目标

- 主题只有一套深色方案。浅色方案和用户可选的强调色不在本合同范围内。
- 工具栏内容固定。可自定义工具栏不在本合同范围内。
- 这些入口提供有界生产路径，不表示完整原版工具兼容。ABEF 的矢量／低位深目标、双击确认和自动滚动样本平移不在 UI 准入范围。BFIL 执行拒绝灯箱参考，UI 尚无行插入／删除控件。FRMV 角点手柄以外的精确多边形边界命中不绑定操作。几何编辑器提供手柄，不包含原版光标素材、自动滚动、数位板路径或消失点射线渲染器。原版 Windows 运行和物理设备结果未验证。
- 已保存的工作区布局会覆盖默认分组高度。`WINDOW_DEFAULTORDER` 应用浮动的默认面板位置；它与本文描述的停靠默认值相互独立。
- 图标由本项目绘制，不复制原版位图素材。
