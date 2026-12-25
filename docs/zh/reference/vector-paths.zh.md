# CEL 与 DGA 的矢量路径

[English](../../reference/vector-paths.md) · [文档索引](../README.zh.md)

遇到线条消失、复制后变粗或保存后文件字节改变，先看图层类型。图层持有记录，子平面列出要绘制的记录和顺序。要修改图形，先选[矢量工具](vector-strokes.zh.md)。要比较实际像素，先选[渲染方式](vector-rendering.zh.md)。

## 选择归档读取接口

下面的 C++23 示例读取普通作画层中保存的线条 ID 和基础半宽。传入已解码文档中的图层即可。结果包含没有被引用的记录，因此条数可能与画面上可见的线条数不同。

```cpp
#include "retas/vector_geometry.hpp"
#include <bit>
#include <cstdio>

void inspect_lines(const retas::Layer& layer) {
    const auto archive = retas::decode_vector_line_archive(layer);
    for (const auto& record : archive.lines) {
        const float half = std::bit_cast<float>(record.value.half_width_bits);
        std::printf("id=%d  base width=%.3f px\n", record.index, half / 8.0);
    }
}
```

| 图层类型 | 读取接口 | 几何记录的位置 |
|---|---|---|
| Line `0x22100000`、Vert-Line `0x24400000`、Temp `0x20000200` | [`decode_vector_line_archive`](../../../include/retas/vector_geometry.hpp) | 图层 `specific` 字节中的六个记录池 |
| Paint `0x21200000`、Select `0x20800000` | [`decode_vector_paint_archive`](../../../include/retas/vector_face_archive.hpp) | `base` 中的六个基础池、另六个区域和材质池，以及独立的边界平面 Border |
| Ruler `0x40004000` | [`decode_vector_ruler_archive`](../../../include/retas/vector_extension_archive.hpp) | `base` 中的线条归档和 Ruler 记录 |
| Shape `0x40002000` | [`decode_vector_shape_archive`](../../../include/retas/vector_extension_archive.hpp) | `paint` 中的 Paint 归档和 Shape 记录 |

用 `VectorPoolRecord::index` 查找 ID。容器按归档顺序存放记录，ID 可以不连续。例如一个池只有 ID 2 和 90，容器就只有两个元素。直接取第 90 个元素会越界。每条记录的 `suffix` 要跟随它的 ID。

子平面类型决定要读哪些列表。Pure Line 使用 `0x21110001` 或 `0x21120001`，Vert-Line 使用 `0x21210001` 或 `0x21220001`，Paint 使用 `0x22100001` 或 `0x22100002`。对 Ruler 和 Shape 的组合子平面，`vector_extension_plane_references` 可以同时读出基础列表和扩展列表。多条扩展记录可以引用同一条线或同一个区域。[扩展归档测试](../../../tests/vector_extension_archive_contracts.cpp)覆盖了这种引用关系和 Shape 独立的 Border。

## 沿记录池追踪一条线

文件中前六个池依次为顶点 Vertex、宽度节点 Scale、子曲段 Subcurve（SC）、模型曲线 Model（MC）、端点描述 CrossPoint（CP）和线条 Line（LC）。从子平面的 LC 列表可以还原笔画顺序。

1. 每条 Line 按顺序记录 Model ID 和方向选择值，另存 Float32 基础半宽和 `AAAABBBBGGGGRRRR` 排列的 Color64。选择值为零时反向遍历该成员。读写往返时保留选择值的原始位模式。
2. 每个 Model 持有一串子曲段。标志 `0x1` 表示直线，`0x2` 表示固定宽度。`scalars` 的前四项是中心线包围框，后四项是描边包围框。两个可选的 CrossPoint 分别描述实际首尾端点。
3. 每个子曲段记录两个顶点、整数二次曲线控制点、父 Model 和有序的 Scale ID。顶点邻接表须与子曲段的端点引用相符。坐标相同的顶点可以有不同 ID。按顶点身份闭合时，最后一个端点须引用起始顶点。
4. 每个 Scale 用 Float32 位模式保存参数和倍率。图层每像素对应 16 个原始单位，基础半宽 24 对应全宽 3 px。倍率为 0.5 的位置宽 1.5 px。固定宽度的 Model 忽略这些倍率。

Paint 的 Border 列出顶点、Model 和区域 Region。每个 Region 内嵌外环 Loop，另有独立的孔环和色面 Face 列表。Loop 按方向沿 Model 的一侧行进。一个 Face 同时属于一个 Region 和一个 Paint 平面。标志低四位中，1 表示纯色，2 表示渐变 Gradation，4 表示纹理 Texture。修改 Face 时要核对它与材质之间的双向引用。后六个池依次为 Loop、Region、Face、GradNode、Gradation 和 Texture。各列表的位置见[归档字段](../../../include/retas/vector_face_archive.hpp)和[归属关系测试](../../../tests/vector_face_archive_contracts.cpp)。

## 坐标只换算一次

路径原始坐标以所属图层为原点。原生矢量子平面的宽、高和深度都为零，DPI 为所属图层的 16 倍。当页面与图层 DPI 相等时，页面点 `(12, 9)` 落在原点为 `(4, -2)` 的图层上，对应子平面原始坐标 `(128, 176)`。编辑和复制所读的原始坐标限定在 ±134,217,727 以内。负数要留到各自的换算步骤再取整。

| 输入 | 换算方法 |
|---|---|
| 线条选区的矩形 | 先加上选区原点与图层原点之差，再乘 16 |
| 位图选区 | 先算 `scale = (coordinate_dpi / bitmap_dpi) * 16`，再逐轴计算 `floor((selection_origin - owner_origin) * scale)` |
| 新建的手势临时层 Temp | 使用页面 DPI，宽和高各取页面与图层中较大的值，原点取 `trunc(owner_origin * (temp_dpi / owner_dpi))` |
| Stylos 复用的 Temp | 绑定时保留 DPI，宽高按需分别增大。松笔清空临时内容，保留尺寸 |

位图选区的换算中，平滑、节点标志和线条选区用文档 DPI 作分子，接线和线宽菜单用图层 DPI。[遮罩绑定代码](../../../src/vector/vector_native_mask_scope.hpp)会检查实际位图尺寸。逻辑裁剪框与有效范围没有正面积交集时，仍使用原有效范围。区域检测对实际边缘另按拓扑 DPI 与位图 DPI 的比值取样。页面和图层 DPI 相等时，四倍位图的每个像素对应 4 个原始单位。

在移动过的图层上绘图时，要检查 [Temp 的位置](../../../src/vector/geometry/vector_temporary_coordinates.hpp)。折线进入 Temp 时会增加 `16 * (owner_origin - temp_origin)`。直接写入 Vert-Line 和 Shape 的输入保留图层内坐标。例如线宽矩形的起点为 `(8, 10)`，Temp 偏移为 `(-4, -2)`，最终会命中原始坐标 `(64, 128)`。见[混合 DPI 线宽测试](../../../tests/vector_width_region_contracts.cpp)。

### 跨层复制

[`between`](../../../src/vector/geometry/vector_copy_coordinates.hpp) 读取实际的源子平面和目标子平面。设两者 DPI 分别为 `Ps` 和 `Pt`，所属图层 DPI 分别为 `Ds` 和 `Dt`，图层原点分别为 `Os` 和 `Ot`。一般情况下，各轴按下式换算。

```text
rs = trunc(Ps / Ds)
rt = trunc(Pt / Dt)
q  = Pt / Ps
destination = trunc(q * source + ((Os * rs) * q - Ot * rt))
```

两端的子平面 DPI 和图层 DPI 分别相等时，只需平移 `(Os - Ot) * rt`。此时原点也相同就省略矩阵。显式传入单位矩阵仍会重建材质字段，Float32 位模式可能改变。复制共享 Paint 图形时，所有对应平面必须得到完全相同的矩阵，是否省略也要一致。

仿射复制会变换端点、有效的 CrossPoint 坐标和二次曲线控制点。直线控制点由换算后的整数端点重建。基础半宽乘以 `sqrt(sx*sx + yx*yx)` 后存成 Float32，宽度倍率保持原值。单独镜像会保留两侧归属和方向选择值。[按方向复制线条](../../../src/vector/geometry/vector_boundary_source_copy.cpp)时，选择值为零的成员会反向，宽度参数按 `1 - t` 镜像，首尾描述互换，输出成员统一朝前。复制后的 Texture 独立持有像素，采样密度不变。新记录不继承源记录后缀和纹理元数据。平移、方向和材质归属见[复制测试](../../../tests/vector_boundary_source_copy_contracts.cpp)。

## 改动拓扑时保持引用有效

完整编辑使用公开工具入口。工具内部由 [Editor](../../../src/vector/edit/vector_graph_edit.hpp) 管理私有候选图形的六个几何池，[Integrator](../../../src/vector/geometry/vector_boundary_integrate.hpp) 管理六个 Paint 池和子平面列表。整个编辑期间保留这两个对象。任一步骤失败或取消，都要丢弃这份候选图形。

| 操作 | 需要追踪的记录 |
|---|---|
| 切分或焊接 | 提供的顶点与端点重合时，即使没有内部切分也可能焊接。后续使用保留下来的 ID。原参数 0.25 和 0.75 处连续切分时，第二刀在右侧剩余曲段上的参数是 `(0.75 - 0.25) / (1 - 0.25)` |
| [分离 Model](../../../src/vector/edit/vector_line_detach.cpp) | 移去中间成员时，后半段会成为新线，插到所属平面中原线的正前方，继承线宽和颜色。移去唯一成员会释放 Line，Paint 仍可能需要底层几何 |
| [修复交点](../../../src/vector/geometry/vector_boundary_intersections.hpp) | 保留重复出现的记录和 Region 对的顺序。第一个 Region 优先提供材质。同一轮中已释放的槽位可能再次分配 |
| 重建区域 | 补齐缺失的边界侧时先建外部区域。按调用要求提交交点、处理待重建区域并合并前两个外部区域。省略选区数组和传入空数组对应不同处理路径 |
| 替换材质 | 先解除旧材质的反向引用。最后一个使用者离开后，才释放共享材质和专属渐变节点。同步写回 Face、平面列表和材质引用 |

完整重建描边包围框时，中心线包围框各边扩展 `trunc(half_width * maximum_scale)`。增量更新时，先多扩展一个原始单位，再与原有范围取并集。线宽为零时两者仍可能不同。邻接 Model 的缓存可以改变，而所属 Line 的包围框保持原样。读取或复制原始记录时要保留这些框。

依赖原生指针顺序的操作可能拒绝跨分配页比较。例如一页能容纳 32 个 Region，文件只保存槽位 ID，缺少内存页地址。按 ID 排序会凭空引入比较顺序。详见[交点测试](../../../tests/vector_boundary_intersections_contracts.cpp)和[区域整合测试](../../../tests/vector_boundary_integrate_contracts.cpp)。

## 保存与重开

请求 `SavePolicy::ExactRaw` 前，先检查 [`Document::can_save_exact()`](../../../include/retas/document.hpp)。[底层编码器](../../../src/io/cel/native_cel.cpp)信任调用方的 `unchanged` 参数。传入 true 时，它会直接返回留存的原文件字节。编辑后仍传 true 可能悄悄写回旧画稿。修改过的 CEL 和 DGA 使用默认的 `LegacyCanonical`。

| 阶段 | 处理规则 |
|---|---|
| 直接解码图层归档 | 类型化编解码器保留原始标量位模式、负数哨兵值、记录顺序和后缀 |
| 加载文档 | `decode_cel` 留存输入字节并建立运行时状态。每个池的分配上界取已占用的最大 ID，空池为 -1。依次把首尾 Scale 参数写为 0 和 1，因此单节点的最终值为 1 |
| 规范保存 | 按 ID 排序池记录，保持列表顺序。可空引用的负值统一为 -1。空 Model 目标写为类型 0、ID -1。Model、Face、Gradation、Texture 和 Shape 标志保留 `0x0000ffff`，Ruler 保留 `0x00f0ffff` |
| 重开 | 加载器重新建立分配状态。即使线条几何和像素一致，文件头里空闲的高位槽号也可能降低 |

加载时，Common 位置单位 -2 转为 -1，未通过 `reference > 0` 的参考值转为零。位置数值和缓存坐标保留。普通作画层的 Model 原父引用为负数或指向另一条现存 Line 时，唯一将它列为成员的 Line 成为运行时父线。多个所有者同时认领会导致类型校验失败。见[作画层加载代码](../../../src/io/cel/vector_geometry.cpp)和[几何测试](../../../tests/vector_geometry_contracts.cpp)。

[规范写入器](../../../src/io/cel/native_vector_canonical.cpp)在私有归档上工作。运行时的 `runtime_vector_high_water` 覆盖相应文件头字段，且须涵盖所有已占用的槽位。例如释放槽位后，池中只剩 ID 0，分配上界仍可能是 64。保存时会写入 64，重开后重建为 0，再次规范保存就写入 0。重开后未做修改，按原样保存仍会保留 64。[规范保存测试](../../../tests/vector_canonical_save_contracts.cpp)覆盖这两种策略。

非纯色 Face 可以在 `Layer::runtime_vector_face_colors` 中保留运行时颜色。用 `store_vector_paint_archive` 或 `store_vector_shape_archive` 同步更新字节和这张表。CEL 只给纯色 Face 内嵌颜色，因此重开后纹理或渐变会失去额外的颜色。嵌入纹理的像素、填充字节、压缩数据和元数据仍属于材质。

类型化解码器抛出 `FormatError` 时，文档加载器或规范写入器可以保留图层原始数据。无法渲染时，普通保存可以沿用旧预览。v5 高质量预览需要受支持的渲染路径，资源超限也会报错。交付图像前，另行检查[渲染结果](vector-rendering.zh.md)。
