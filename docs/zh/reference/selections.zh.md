# 选择并编辑部分画稿

[English](../../reference/selections.md) · [文档索引](../README.zh.md)

在画布上选择**选择范围**及相应的子工具。将**选区合并方式**设为新建选区、追加选区、减去选区或与选区相交。选区限定编辑范围，当前平面和[图层](layers.zh.md)面板中的勾选项决定编辑哪些画稿内容。

## 创建和调整选区

| 任务 | 工具或命令 |
| --- | --- |
| 圈定范围 | 拖出矩形或椭圆，用套索圈选，用磁性套索沿边缘选择，或用折线选择逐点定位。 |
| 调整边缘 | 使用选择笔或擦除选择涂抹。 |
| 选择连通像素 | 用参照编辑图层或参照全部图层点选。参照选项可以将来源限制在勾选的图层、参照层或一个组内。 |
| 找出封闭区域或碎点 | 用收缩选择或选择碎点画出套索。这两种工具会检查套索内的画稿。 |
| 同时移动图像和选区 | 在非笔刷类的选择范围工具中开启**联动选区与图像**。使用新建选区模式，从已有选区内部开始拖动。 |
| 只移动边界 | 在变换工具中选择**仅移动选区边界**，图像保持原位。 |

**编辑 > 全选**覆盖整个页面。**取消选择**解除范围限制。**清除选中区域**擦除画稿，保留选区。**反选**（`EDIT_SELECTINVERT`）反转当前覆盖率。复制和粘贴详见[剪贴板与浮动选区](floating-selection.zh.md)。

Mac 上按 Command，其他桌面端按 Ctrl，点图层缩略图可按原始 Alpha 建立选区。同样操作蒙版缩略图会读取灰度覆盖率。选区命令栏跟随变换后的选区，油漆桶调用[用当前色填充](fill-and-gradients.zh.md#直接填充选区)。它与主命令栏分别设置。

设置里的**没有选区时**默认为**保持无选区**。改成**整个画布**后，在没有活动选区时，复制、剪切、清除和画稿变换会使用整个页面。实际选区优先于这一设置。设置保存为 `useCanvasWithoutSelection`。STAR 在操作内部使用这个临时范围，撤销时无需多撤销一次全选。

### 决定一条矢量线要编辑多少

在 DGA 画稿中，通过**矢量线条**设置跨越选区边界的笔画如何处理。高亮显示会预览受影响的部分。切换偏好会保留原有蒙版和画稿。

| 选项 | `lineSelection` | 对跨界线条的处理 |
| --- | --- | --- |
| 只选区域内的部分 | `0x321`（默认） | 编辑选区内的线段。 |
| 接触即选整条 | `0x322` | 编辑整条线。 |
| 完全包含才选整条 | `0x324` | 保留这条跨界线。 |

复制、剪切、清除和变换作画线条时都会使用这项设置。局部删除线条时，STAR 可以将操作放入队列，利用画稿的空间索引处理。处理整条线时会先在独立副本上准备标记，再复制或删除。

## 在代码中读取选区

`retas::RegionSelection` 属于当前的 `Document`。**选区载体**是存放选区位图的实际表面。在 [selection.hpp](../../../include/retas/selection.hpp) 中，`bounds` 和 `mask` 采用载体坐标。加上 `origin` 即可得到文档坐标，也可以直接调用 `document_bounds()` 和 `contains_document(x, y)`。移动后的载体可能超出页面。

| `SelectionLayerState` | 覆盖范围 |
| --- | --- |
| `Cleared = 0` | 没有活动选区。 |
| `FullPlane = 1` | 清除等操作处理整个平面。保存的边界仍然影响历史。 |
| `Rectangle = 2` | 矩形范围，可能已有位图。 |
| `Mask = 3` | 不可变的蒙版。每个像素用一位标记是否有覆盖，灰度块另存 8 位数值。边界内可以有未选中的像素。 |
| `VectorIndicated = 4` | 位图外另有矢量缓存和 `vector_cache_origin`。光栅操作读取位图。 |

`carrier_size` 记录物理宽高。尺寸解析函数遇到 `{0,0}` 时使用页面尺寸，并要求提供的蒙版与解析后的尺寸一致。传入的选区同时省略尺寸和蒙版时，`select_region` 会先继承当前尺寸。`carrier_dpi` 为零时从文档取得 DPI，显式给出的 DPI 必须是有限正数。`project_selection` 将选区平移到同一像素网格上的目标，调用前应检查 DPI。

`set_region_selection` 直接设置运行时状态。需要记录一次编辑并将待写回的浮动内容纳入同一次撤销时，使用 `select_region`。单独编辑选区会保留画稿的修改标志，刷新矢量指示时可能更新标记。回放时，状态 4 会变为 Mask，丢弃矢量缓存，并使用当前矢量设置。位图尺寸相同时保留当前 DPI，重建不同尺寸的位图时采用保存的 DPI。回放 Cleared 时保留当前尺寸和 DPI。通过 `commit_raster_selection` 同时编辑画稿与选区时，会保留确切的选区状态、缓存和 DPI。

## 用文档 API 调整选区范围

用 `coverage_document(x, y)` 读取文档坐标下 0 到 255 的覆盖率。`contains_document` 判断几何上是否选中。追加取较大值，相交取较小值，减去取差值且最低为零，反选使用 `255 - 覆盖率`。光栅绘制和擦除按覆盖率控制效果。矢量橡皮整条删除或擦至交点时仍按几何规则处理。

已有选区的调用方可以使用下列[文档操作](../../../include/retas/document.hpp)。下文按半径处理选区、按颜色选择和转换选区层的操作是库接口。前面的套索工具使用各自的输入方式和参照设置。

- `combine_selection_mask` 接受与载体等大的输入蒙版和局部请求范围。新建或追加即使没有选中位，也可能保留请求范围或并集边界。减去和相交通常会收紧到选中像素的范围，结果为空则清空选区。原选区已清空或覆盖整个平面时，页内相交按新建处理，即使蒙版全为零也可能保留请求边界。
- `invert_region_selection` 将 FullPlane 变为 Cleared。其他活动状态先在载体内翻转页面范围的位，再清理旧边界超出页面的条带。若旧边界四边都严格位于页面内部，结果直接用页面边界，否则重新测量载体中所有选中位的范围。
- `morph_region_selection` 接受 Rectangle、Mask 和 VectorIndicated，半径须为非负整数。扩张在方形窗口内取逻辑或，收缩取逻辑与。两者都先按列再按行扫描。扩张按半径扩大工作范围，收缩固定扩一像素。与平移后的页面有交集时使用交集。工作区必须位于载体内。区外样本不参与运算，因此覆盖整页的实心 Rectangle 即使大幅收缩也能保留。

已有打开的 `retas::Document& doc` 和符合条件的选区时，用载体 DPI 换算毫米。72 DPI 下 0.1 毫米换算为零像素。符合条件的操作即使半径为零也会记录历史。

```cpp
#include <retas/document.hpp>
#include <retas/selection.hpp>

bool expand_selection(retas::Document& doc) {
    const auto dpi = retas::selection_carrier_dpi(doc.region_selection, doc.data.base.dpi);
    const int radius = retas::selection_morphology_radius(0.1, dpi);
    return doc.morph_region_selection(
        retas::SelectionMorphology::Expand, radius, "Expand");
}
```

### 按颜色匹配

`Document::select_color` 要求当前图层和平面可见，排除类型编号带有 `0x40000000` 位的图层。它先写回浮动内容，再确定要扫描的当前平面。`Color` 和 `NotColor` 替换选区，`ColorAdd` 追加匹配范围，`ColorSpace` 接受显式的追加标志。返回 true 表示已记录命令，即使没有匹配项。光栅替换结果为空时清除选区，追加结果为空时保留选区。

[光栅扫描](../../../src/document/selection/selection_color.cpp)覆盖页面与源位图的交集，按图层原点减去载体原点进行平移，不按 DPI 重采样，也不检查连通性。已存储像素的比较规则由位深决定。

| 位深 | 与参考色 `Pixel` 相等的条件 |
| --- | --- |
| 1 | 存储位等于参考色的 alpha 是否非零。 |
| 8 | 字节等于 `255 - (reference.r >> 8)`。 |
| 2、16、24 | 已存储像素均不匹配。 |
| 32 / 64 | 精确比较 RGBA，包括透明像素的 RGB。32 位取各通道的高字节，64 位取完整的 16 位通道。 |
| 32 / 64，模式 4 | alpha 等于在相应精度下计算的 `(4897*R + 9611*G + 1876*B) >> 14`。 |

缺失的图块匹配透明参考色。在 32 位模式 5 下，白色参考色也匹配缺失图块，透明或白色参考色还匹配已存储的白色 RGB。`NotColor` 对上述结果取反。

查询时若当前平面为模式 4，`ColorSpace` 不可用。若查询通过后，浮动内容落下时切换到了模式 4 平面，本次命令仍会在该平面上执行，下次查询才按新模式判断。位深低于 32 位时只记录历史，光栅选区保持原样。32 或 64 位时，在 [YIQ 空间](../../../src/document/selection/selection_color_math.hpp)中检查 alpha 非零的像素。令 `C = sqrt(I*I + Q*Q)`，选中满足 `Y + C > 1.05` 或 `Y - C < -0.2` 的像素。对于矢量数据，应用选区标志的第 0 位置位时渲染位图，清零时直接标记图元。回放选区会根据恢复的位图和当前偏好重新计算指示标记。

## 将选区保存为图层

CEL 和 DGA 保存画稿图层。要保存运行时蒙版，可调用 `doc.selection_to_layer("Save selection")`。命令在末尾追加一个选区层（`0x10008000`，不透明度 50），包含一个 1 位平面（`0x10000001`，固定色 `0xffff00007fff0000`）。当前选区和浮动图像保持原样。撤销会移除该图层，并保留之后对选区的修改。无活动选区时返回 false。

导出会复制完整载体的尺寸、DPI 和原点。已有位图时，以实际存储的所有位为准，包括边界之外的位。每个 256 × 256 图块独立占用 8192 字节，高位在前。例如，像素 `(255,255)` 使用图块 `(0,0)` 中第 8191 号字节的最低位，`(256,255)` 使用图块 `(1,0)` 中第 8160 号字节的最高位。导出会保留已分配的空图块，标准 CEL 编码可以丢弃这些空块。

- `layer_to_selection` 在写回浮动内容前绑定当前选区层，按原像素坐标读取其唯一平面，保留当前 DPI，并按需扩大载体。左侧和顶部的补齐量向上取到 256 的整数倍。对于 8 × 8 的页面和载体，图层原点 `(4,-2)` 会产生原点为 `(-252,-2)` 的 264 × 11 载体。源位 `(2,1)` 对应文档点 `(-250,-1)`。空源会清除选区并记录历史。
- `combine_selection_layer(false, label)` 追加范围。传入 `true` 则减去范围。将载体 DPI 除以源位图 DPI 后向零截断，按该倍数复制像素。比值小于一时不传输像素。源图层的 1 位元数据必须一致，逻辑边缘以外的填充位必须为零。

## 通过核心接口或命令行清除画稿

`execute_clear_menu` 要求先结束待提交的画稿编辑。它处理可见、选中且可操作的图层及符合条件的子平面。光栅平面在 FullPlane 下释放全部图块，在 Rectangle 下只释放被完整覆盖的 256 × 256 图块。Mask 和 VectorIndicated 使用位图的实际 DPI，目标与源 DPI 比值低于一时跳过传输，否则会优化受影响的图块。当前平面处于模式 4 时，整个操作仅作用于该平面。对每个置位的像素，[复制 alpha](../../../src/document/raster_clear_menu.cpp) 在 1、2、8、16 或 24 位下分别写入 1、3、255、255 或黑色。32 位和 64 位图像在此模式下清零 alpha 并保留 RGB。

光栅历史会将映射后的选区边界裁到各个平面内。每条边按 `trunc((edge + selectionOrigin - layerOrigin) * planeDPI / layerDPI)` 计算。即使删除整个平面，历史也只绑定这份已保存的矩形，因此调用方应提供完整边界。分别检查 `performed`、`storage_changed` 和 `history_recorded`。空区域也可能记录历史而不改变像素。

[命令行处理器](../../../src/cli/process.cpp)接受以文档像素为单位的显式矩形或 `--selection-all`。第一条示例保存蒙版，第二条将清除选中画稿后的结果另存为其他文件。

```sh
paintman_process input.cel mask.cel selection-to-layer --selection 255 255 2 1
paintman_process input.cel cleared.cel clear --selection 10 20 30 40
```

## 源码与测试

- [工具预设](../../../src/tools/process.cpp)、[选区控件](../../../src/studio/app/process_options.cpp)、[画稿命令](../../../src/studio/app/drawing_tools.cpp)和 [STAR 交互测试](../../../tests/studio/workbench.cpp)。
- [历史](../../../src/document/document.cpp)、[载体测试](../../../tests/selection_carrier_contracts.cpp)、[反选](../../../tests/selection_invert_contracts.cpp)、[形态运算](../../../tests/selection_morphology_contracts.cpp)和[颜色测试](../../../tests/selection_color_command_contracts.cpp)。
- [选区层转换](../../../src/document/selection/selection_layer_bridge.cpp)、[导出测试](../../../tests/selection_layer_bridge_contracts.cpp)、[导入测试](../../../tests/layer_selection_bridge_contracts.cpp)、[清除](../../../src/document/clear_menu.cpp)和[清除测试](../../../tests/clear_menu_contracts.cpp)。
