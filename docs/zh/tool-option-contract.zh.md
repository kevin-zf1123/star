# 工具参数与选区菜单命令

## 范围与所有权

`MainWindow` 拥有 25 个已注册公共 tool-option 命令的生产 QAction，每个 action 查询并执行当前工具的 provider。provider 拥有 typed 设置及已映射 native PFF [应用偏好适配](application-preferences-contract.zh.md)；`Document` 拥有画稿与历史。公共注册表保留原始命令名及其拼写，公共 ID 2510 保持空缺。

`GeometryToolOptions` 拥有 `LineToolSettings` 和 `ShapeToolSettings`。LINE/CURV 共用 `Tool/LineTool`，SHAP 使用 `Tool/ShapeTool`。生产工具面板提供 LINE 和 SHAP；CURV 保留独立的 headless 交互入口。原版休眠的 `PEN ` provider 没有生产工具入口，也不配置 PNCL。

## 命令与参数合同

下表中的支持项返回 query state 1，与当前布尔存储值无关；其余返回 state 2。对话框控件禁用时，其公共命令仍可能受支持。

| Provider | 支持的公共 ID |
| --- | --- |
| LINE/CURV | 2505 InOn、2506 OutOn、2508 MagnetOn、2514 AngleLock、2521/2522 线宽 |
| SHAP | 2502 ShapeType、2508 MagnetOn、2514 AngleLock、2515 HVRateLock、2516 StartCenter、2521/2522 线宽 |
| SLRC | 2502 ShapeType、2503 CreateType、2514 AngleLock、2515 HVRateLock、2516 StartCenter、2517 MoveImage |
| BRSH | 2502 Pattern、2507 SamplingOn、2509 PressureOn、2521/2522 线宽 |
| ABRS | 2507 SamplingOn、2509 PressureOn、2521/2522 线宽 |
| BKT | 2501 CurrentSet、2511 CloseGapOn、2512 StopIfLeaked、2518 UseLightLine、2519 UseLightColor、2520 FillSeparated |

其他既有 provider 沿用各自的 `option_state` 和 `execute_option` 合同。缺少 provider 时禁用 action，保留所有 provider 的状态。不支持的命令不会继续修改其他工具的填充设置或旧画笔半径。导入 `shortcut.rac` 的公共 ID 解析到同一组 QAction。

LINE 默认线宽为 .5 mm / 5 px，InOn/OutOn 关闭，长度为 5 mm / 50 px，MagnetOn 关闭、强度为 2，AngleLock/PatternRect 关闭。SHAP 使用 `ShapeToolSettings` 的默认值：矩形、五个多边形顶点、轮廓开启、填充关闭、黑色 Color64 和 1:1 比例。两个 provider 刷新控件时保留非活动单位和导入的原始设置；只有实际编辑或执行命令才写入受限值。Shape 颜色按钮将当前主色的完整 Color64 复制到对应材料，保留全部 64 位。SHAP 活动时，主色变化在仅开启 CreateLine 时更新轮廓颜色，仅开启 CreateFill 时更新填充颜色；两者同时开启或同时关闭时保留两种材料颜色。仅选择 SHAP 保留已存储颜色；上述操作保持当前主色不变。

| 数字控件 | UI 允许值 |
| --- | --- |
| Line/Shape 线宽 | .1..10 mm，步长 .1；1..100 px，步长 1 |
| Line 入锋/出锋长度 | 0..200 mm，一位小数；1..2000 px |
| MagnetPower | 1..3 |
| Shape PolygonPoints | 3..32 |
| Shape RateWidth/RateHeight | .1..20，一位小数 |

线宽命令只修改当前全局单位，到达边界时返回 handled/no-change。Shape 形状命令循环 0/1/2；已保留的 type 3 执行该命令后回到 0。type 3 没有可见选项，其线宽控件可编辑，其他模式与材料控件禁用。可见形状中，PolygonPoints 只在多边形模式启用，轮廓材料控件要求 CreateLine，填充颜色要求 CreateFill。磁吸强度、比例值和角度编辑分别要求 MagnetOn、HVRateLock、UseRotate。

Line PatternRect 禁用入锋、出锋和磁吸控件，同时保留其数值；公共命令仍遵循 provider 查询矩阵。SLRC 同样在 Replace 时启用 MoveImage 编辑、HVRateLock 时启用比例值、UseRotate 时启用角度编辑。公共 CreateType 命令循环新建、添加、删除、交集，包含交集。三个持久化的 expansion 字段保留既有潜在存储语义。

参数变化修改偏好，不增加画稿历史或 dirty。当前颜色发布允许同步回调销毁窗口，包括透明度切换、调色板点击与色见本取色。选择工具时只切换一次最终参数页；同步页签回调可选择更新的工具或销毁窗口，旧外层选择不会覆盖其结果。

## 选区菜单执行

`EDIT_SELECT_VECTOR_TYPE` 要求活动画布。对话框只在对象关系且 Line 开启时启用线条子模式，只在对象关系时启用 Ruler/Shape。Apply 规范化既有位编码，更新应用偏好及全部已打开文档；Cancel 保留原始值。画稿 Undo 保留当前应用偏好。

`EDIT_CLOSEFILL` 立即处理当前选区，即使另一绘图工具处于活动状态，也使用全局 CloseFill slot 8。它先结算待定手势与浮动内容，再解析目标与当前参数；读取 OnlyTransparent、IncludeFill、WholeVector 和吞色线颜色。菜单使用该稳定参数 owner，与活动工具的 PenType、线宽、笔压、视图倍率设置相互独立。

query 允许非零选区状态、可见当前 owner 和可见当前 plane。活动 owner 对应原版的 enabled-owner 运行时门控，已保存的选择标记和 busy flags 与其分离。opaque 或不可读目标安全拒绝。family 含 0x40000000 时拒绝；含 0x20000000 的矢量 family 只允许精确 Paint plane 0x22100001。光栅准入沿用既有 canonical 七位深 worker。

菜单将存储选区 bounds 与 owner 页面求交，选区原点到 owner 原点只平移一次。请求存储匹配当前 raster 尺寸，或矢量 owner 尺寸。它保留实际 bitmap，包括逻辑 bounds 外的位，并按 carrier 裁剪。state 1/2 没有显式 backing 时生成受限矩形，state 3/4 要求实际 bitmap backing。state 4 保留独立的矢量指示 cache。只有 state 2 设置矢量 worker 的 rectangle 标志，其余状态使用 bitmap 包含判定。

worker 在私有 Document 候选上运行；`changed`、`storage_changed`、`performed` 分别可准许一条 PreserveCurrent history。光栅 Close Fill 解非空时，即使量化写入不改变像素，或原版 packed leaf 不写像素，也报告 performed 和完整解 mask 的 damage。空解保留 Redo 与已保存状态；异常或取消不发布候选，成功后刷新共享视图。菜单创建遮罩前检查尺寸为正且像素数可表示。底层工作线程还会校验目标。

## 边界

LINE/SHAP 参数 UI 与持久化独立于 Canvas 渲染适配器。当前 Canvas 保留旧 LINE/SHAP 绘图路径，typed 几何设置、入锋出锋、磁吸、形状材料与 pointer 约束尚未路由到这些手势。headless 几何 session 保留其各自已记录的准入。参数可用不证明旧绘图会消费参数。本合同不增加 CURV/PLLN 或休眠 PEN 的工具激活入口。

菜单不增加参数对话框，也不应用活动工具的 Shift 临时覆盖。应用适配暂存已映射字段供 native Close，未配置的嵌入调用者与现代布局保留 QSettings。CEL/DGA/PFF 格式和公共 C++ 结构布局不变。原版可执行程序像素一致性、x87 状态、实体数位板及 Windows/FreeBSD UI 运行仍是独立证据要求。

## 静态来源与行为检查

已识别的 PaintMan 6.6.0 Windows 数据库及其 PaintMan Win32 导出支持下列指令路径：

| 合同 | 原版函数 / 导出 ASM 行 |
| --- | --- |
| 公共 lowering | `406800`、`40B400`；local ID = public ID + 0x3A33；broker 合同 |
| Line 执行/查询 | `5522A0`、`552390`；554770..554914 |
| Shape 执行/查询 | `55DA30`、`55DB50`；572473..572632 |
| 当前单位线宽限制 | `534CE0`；506210..506272 |
| Shape 控件门控/数值范围 | `723040`、`7236E0`；1317755..1317866、1318329..1318515 |
| Shape 当前颜色通知/复制按钮 | `722A30`、`722CF0`、`722DF0`；1317044..1317102、1317369..1317399、1317481..1317513 |
| Rect 执行/查询 | `5651D0`、`5652B0`；584915..585044；`56520C..565214` 将下一 CreateType 与 3 比较 |
| Close Fill 查询/菜单 | `66D920`、`670450`；1031131..1031167、1035749..1035986 |
| Close Fill performed history | `5FB740 -> 5F57D0 -> 604250`；837833..837900、828272..828289 |

生产检查覆盖导入键盘快捷键、支持和不支持的命令、独立参数 owner 与单位、重启、主色通知与材料颜色复制、原始 Color64 保留、禁用控件门控、隐藏形状模式、同步页签重入与颜色发布时销毁窗口、矩形/交集设置、光栅/矢量菜单结果、选区原点/backing、performed history、packed backing、Undo/Redo 和 CEL 编码重开。这些是结合原版静态证据的重建行为检查。

```sh
cmake --build build/macos-arm64 --target PaintMan paintman_palette_ui_contracts paintman_tool_option_ui_contracts paintman_select_rect_ui_contracts paintman_selection_ui_contracts paintman_fill_options_ui_contracts paintman_close_fill_geometry_contracts paintman_fill_contracts paintman_native_storage_contracts paintman_consecutive_fill_contracts -j4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(palette_ui|tool_option_ui|select_rect_ui|selection_ui|fill_options_ui|close_fill_geometry|fill|native_storage|consecutive_fill)_contracts$'
```
