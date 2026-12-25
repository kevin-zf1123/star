# 渲染矢量图层并检查结果

[English](../../reference/vector-rendering.md) · [文档索引](../README.zh.md)

要取得整页图像，用 `DocumentData::composite(32)`。要检查页面上的一个像素，用 `composite_pixel(x, y)`。如果画布和输出有差异，先确认颜色来自哪个图层、图层 DPI 和预览类型。作画平面可以为整层线条提供统一的颜色，而保存的 Line 各自也带有颜色。

## 比较单点和整页结果

下面的 C++23 示例接收已解码的文档和页面内的坐标。先检查[文档渲染能力](../../../src/document/document.cpp)，因为能正常解码的[归档](vector-paths.zh.md)也可能含有超出渲染器支持范围的画稿。

```cpp
#include "retas/document.hpp"
#include <stdexcept>

retas::Pixel check_pixel(const retas::DocumentData& drawing, int x, int y) {
    if (drawing.has_unrendered_content())
        throw std::runtime_error("Incomplete drawing");
    const auto image = drawing.composite(32);
    const auto sample = drawing.composite_pixel(x, y);
    if (sample != image.pixel(x, y))
        throw std::runtime_error("Pixel mismatch");
    return sample;
}
```

单点接口使用 32 位路径。要比较 64 位结果，读取 `drawing.composite(64).pixel(x, y)`。即使 32 位能成功输出，64 位也可能超出内存上限。页面效果及部分 Paint 或文字设置会让单点查询渲染整页。

在[混合 DPI 示例](../../../tests/vector_coordinate_routes_contracts.cpp)中，216 DPI 图层的原点为 `(4, -2)`，图层内的蓝线会经过 144 DPI 页面的 `(13, 4)`。图层不透明度为 50% 时，32 位输出的 alpha 为 127，64 位为 32767。叠在不透明绿色上时，32 位结果为 `(0, 128, 127, 255)`。

## 选择渲染方式

| 请求 | 几何和材质 | 放置方式 |
|---|---|---|
| [普通页面合成](../../../src/document/document.cpp) | 使用保存的线条颜色和 Paint 材质，通常每轴采样两次。混合 Paint 层的线条和色面共用绘制表面 | 尺寸与 DPI 匹配时在图层内渲染。Line、Vert-Line、Temp、Paint 和 Select 的尺寸或 DPI 不同时使用整页大小的输出 |
| [普通作画预览](../../../src/canvas/preview.cpp) | 每个 Vert-Line 平面使用自己的覆盖遮罩和 `Common.color`。带纹理的笔画还可以使用 STAR 渲染好的笔刷材质 | 正式缓存采用图层尺寸和 DPI。DPI 不同的普通转写会保留下层画面 |
| [直接重绘参考图](../../../src/vector/vector_direct_context.hpp) | Line、Vert-Line、Temp、Paint 和 Select 按请求的质量使用自身材质 | 矩阵包含图层原点，转写目标时从零开始 |
| [Ruler](../../../src/io/cel/vector_ruler_render.cpp) 和 [Shape](../../../src/io/cel/vector_shape_render.cpp) | 只有扩展记录发出绘制命令，配套平面提供记录 | 先在图层内绘制缓存，再应用一次图层原点 |
| [原生图像和文件预览](../../../src/vector/render/vector_line_output.cpp) | 调用者选择标准图像、普通预览或高质量预览。请求决定采样、背景和参与的图层 | 单独检查实际保存的预览和页面合成结果 |

[打印 CEL](printing.zh.md) 时，图层类型决定缓存和转写规则。打印路径按图层 DPI 准备颜色缓存。即使整页直接重绘能看到线条，DPI 不同的颜色缓存也可能让纸面保持原样。

普通 32 位作画缓存中，完全覆盖的样本向字节遮罩写入 255，与 Line 的 alpha 无关。两倍采样时，四个样本中覆盖两个得到 127。渲染器按平面逆序在透明白底上应用各平面颜色，整层只转一次直通颜色。先蓝后红，两个遮罩覆盖值都为 127 时，结果为 `(85, 1, 170, 191)`。正式 64 位缓存接收 8 位遮罩转写时会保留初始的透明白色。[线条缓存测试](../../../tests/vector_line_cache_contracts.cpp)覆盖两种深度。

对带纹理的作画笔画，预览会先从普通覆盖处理中排除对应的 Line ID，再叠加渲染好的材质，避免实色线条从纹理里透出来。笔画附加记录见[笔刷几何指南](../brush-geometry.zh.md)。

### 放置裁剪或变换后的图像

[`VectorRenderContext`](../../../include/retas/vector_render.hpp) 保存输出尺寸、深度、分辨率、每个目标像素的原始单位数、原点、半开裁剪框和采样倍率。DPI 匹配时每像素 16 个原始单位。直接重绘用 `(owner_dpi / target_dpi) * 16`。例如从 216 DPI 到 144 DPI，每个目标像素对应 24 个原始单位。

对[仿射变换的块](../../../src/vector/vector_clipboard_context.hpp)，先用逆矩阵变换四角，将四个极值向零截断，再把得到的完整包围框正向映射。只扩展原始框的右边和下边。深度至少为 8 时，两倍采样的基础扩展量为原始比例的一半，四倍采样为四分之三，取整数部分。其余模式从零开始。如果正向映射后右边或下边有一边不足，两边的扩展量就都加一。坐标须有限，量化后的绝对值须小于 `2^30`。见[旋转和镜像测试](../../../tests/vector_affine_context_contracts.cpp)。

## 排查笔画或端帽缺失

[已保存线条的解码器](../../../src/io/cel/vector_geometry.cpp)先检查曲段连通和双向邻接，再跳过端点重合的曲段。原生存储路径中，只要两端坐标相同，即使二次曲线控制点相距很远也会跳过该段。下一段保留原来的端帽位置，文件记录不变。公开的 `decode_vector_line_geometry` 用于独立的开放链。闭合、共享或含有已保存端点描述的路径使用文档合成。

Line、Vert-Line、Temp 和 Paint 的线条用 `flags & 3` 区分直线与曲线、固定与可变宽度。Shape 与 Ruler 的已保存线条在这两位之外还接受保留位 `0x10` 和 `0x20`，并要求链条彼此独立。可变宽度的直线段可以用同一个宽度节点表示两端。真正的二次曲段至少需要两个节点。同参数节点保持原顺序。直线逐个使用，二次插值用左侧最后一个同参数节点。

一个 CrossPoint 包含十四个 32 位字。第 0、1 个字给出两侧类型，第 2、3 个字保存 Float32 裁剪参数，余下各对依次为 `point0`、`control0`、`middle`、`control1` 和 `point2`。只要存在描述记录，即使两侧类型都是零，也会覆盖默认端帽。Line 的方向选择值会改变端帽分配，保留实际端点描述顺序。

| 类型 | 作用 |
|---|---|
| 0 或 3 | 用两个外端点直连 |
| 1 | 加入中点并裁剪原始线身样本 |
| 2 | 通过对应控制点和中点采样半段二次曲线 |
| 4 | 加入中点，不裁剪线身 |

类型 1 的正向侧样本必须严格位于首端第二个裁剪值与尾端第一个裁剪值之间。反向侧使用首端第一个和尾端第二个裁剪值。只有激活的半边施加限制。下界为 0.5 时，恰好位于 0.5 的样本被排除。渲染器不会在那里插入新样本。见[存储线条测试](../../../tests/vector_stored_line_contracts.cpp)和[裁剪测试](../../../tests/vector_shape_render_contracts.cpp)。

## 追踪块内的绘制顺序

渲染器以 256 × 256 像素的物理块为单位工作。子平面按保存顺序逆向绘制。一倍采样时，线条平面逆序绘制 Line。两倍采样时按正序绘制，每个平面把累计样本写入共享表面一次。整层最后统一合成一次。即使只输出一个像素，也要保留原来的物理块和材质坐标。

- **Ruler** 在每个块开始时使用平面颜色，按保存顺序遍历命令。只要 Line 保存的包围框与块相交，即使 Model 没有画出任何像素，当前颜色也会改变。下一个圆沿用该颜色。原始半径为 32、比例为 16 时，[圆采样器](../../../src/vector/render/vector_render.cpp)划分成 `2 * trunc(32 / 16) + 4` 个区间，首尾都采样。见[颜色继承测试](../../../tests/vector_ruler_render_contracts.cpp)。
- **Shape** 在一倍采样时逆序遍历命令，两倍时正序。每条命令先画 Line，再画所属 Region 的第一个 Face。两倍采样时两部分分别写入共享表面。命令带有 Line 时由它保存的包围框控制整条命令，否则使用区域外环的框。Model 描边框错位可能只隐藏轮廓，Line 框错位则可能连色面一起隐藏。
- **Paint** 先处理外轮廓，再按保存顺序处理孔洞。只有外轮廓的框决定访问哪些块。两侧属于同一 Loop 的边会中断轮廓输出，但仍参与区域查询。归属、材质采样和撤销见 [Paint 模型](vector-paint.zh.md)。

有轮廓点进入块时，[色面渲染器](../../../src/vector/render/vector_face_render.cpp)对排好序的扫描线交点两两配对。嵌套或重叠的孔洞可能留下一个有填色的岛。如果没有点进入块，块中心须命中外轮廓并避开所有孔洞。穿过中心的内部线条可能因此排除整个块。[复杂色面测试](../../../tests/vector_native_face_topology_contracts.cpp)和[混合孔洞测试](../../../tests/vector_mixed_hole_contracts.cpp)检查了整页和裁剪输出。

只要边界连通、按顶点 ID 闭合且两侧归属相互对应，实际渲染可以接受交叉和分支。公开的 [`project_vector_paint_plane`](../../../include/retas/vector_face_archive.hpp) 对轮廓有更严格的要求。即使这项严格检查失败，文档仍可能正常渲染。失效引用、归属冲突、奇数个扫描线交点和无效的活动材质参数都需要排查。

## 用喷枪效果柔化颜色边界

[`execute_vector_airbrush_effect`](../../../include/retas/vector_airbrush_effect.hpp) 把选中材质换成一份共享纹理，保留 Border 边界。所属 Paint 或 Select 图层须可见且可操作，当前 Paint 子平面也须可见。[CEL 加载器](../../../src/io/cel/native_cel.cpp)会将 Select 标为不可操作。提供此操作前先检查 `can_apply_vector_airbrush_effect`。

对[两个相邻的红、蓝矩形](../../../tests/vector_airbrush_fixture.hpp)，各宽两个像素，运行 `paintman_process colors.cel soft.cel airbrush-effect --px 1` 后，纹理中一行的 8 位 RGB 值如下。

```text
(255, 0, 0)   (170, 0, 85)   (85, 0, 170)   (0, 0, 255)
```

[实现](../../../src/tools/vector/vector_airbrush_effect.cpp)按图层 DPI 换算毫米，半径范围是 0 到 4096 px。空外轮廓会被跳过。应用标志第 0 位开启且选区已清除时，处理剩余全部区域。选区活动时只接受缺少 Face 或 Face 带标志 1 的区域，状态 2 到 4 还须命中矩形或位图。第 0 位关闭时，子平面的范围标志为零就接受剩余全部区域，否则 Face 须同时带有标志 1 和 `0x10000`。

收集器将不同的运行时 Color64 值排序，缺少 Face 时用透明白。颜色类别不超过一类时材质保持原状。达到两类时，即使半径为零也可以生成纹理。

| 颜色类别数 | 均值计算 |
|---|---|
| 2 到 250 | 将像素匹配到排好序的原始颜色。两种颜色量化成相同字节时，采用第一个完整的 16 位通道颜色 |
| 251 及以上 | 读取实际渲染的像素，8 位通道乘以 257 展开 |

Alpha 取全部有效样本的整数均值。RGB 只统计非零 alpha 样本，各样本等权。全部透明时 RGB 取白色。接着执行两轮颜色扩展，按左、右、上、下的顺序写入相邻透明像素。每轮都从该轮开始前的快照读取。

将原始范围的每条边乘以 `图层 DPI / 平面 DPI`，向零取整后外扩一个图层像素。临时光栅和蒙版仍按每像素 16 个原始单位处理。若经过选区清理，改用剩余蒙版的边界。将得到的矩形再扩展 `radius + 1`，得到纹理窗口。颜色不超过 250 类且窗口与图层局部范围相交时，取两者的交集。类别更多时保留原窗口，图层外补透明白。纹理的标志为 `0x12`，两个缩放值都是 16。原始坐标原点按子平面与图层 DPI 的比值换算。撤销范围按相同比例换算后，Paint 历史代码再增加 16 个原始单位的边距。[效果测试](../../../tests/vector_airbrush_effect_contracts.cpp)核对了边界颜色、窗口和 250 到 251 类的切换。

## 导出前处理失败

即使可见的曲线看起来正常，也要检查隐藏的同级平面和当前材质。[准备代码](../../../src/vector/render/vector_stored_render_costs.hpp)会计入几何、重复绘制命令、完整物理块、临时存储和纹理解码。很小的裁剪区域也可能需要完整源数据。读取内嵌纹理时，在解压前后和处理各块时检查取消请求。

公开几何渲染器用 `std::invalid_argument` 表示输入无效，`std::length_error` 表示资源超限，`std::runtime_error` 表示取消。绘制失败时保留源归档。只看留存的缩略图无法确认每一层都能导出。
