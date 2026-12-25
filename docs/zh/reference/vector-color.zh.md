# 按颜色选择矢量对象与局部改色

[English](../../reference/vector-color.md) · [文档索引](../README.zh.md)

要在当前平面上查找保存颜色完全相同的笔画，调用 `Document::select_color`。要给与矩形相交的对象改色，使用 `line-color`。要填充空白区域或修改已标记的笔画，见[填充与改色命令](vector-paint-commands.zh.md)。[CEL 上色记录](vector-paint.zh.md)中，线条（LC）包含模型曲线（MC），模型曲线又包含子曲线（SC），面则附着在区域上。

## 整条或局部改色

输入 CEL 的当前平面应含一个覆盖测试区域的纯红矩形，可使用[样本 `vector_paint_fixture()`](../../../tests/vector_document_geometry_fixture.hpp)。在仓库根目录运行以下命令，假设 `paintman_process` 已构建到 `build/core`。

```sh
build/core/paintman_process square.cel whole.cel line-color --color64 4567abcd23451234 --whole-vector 1 --color-rect 10 10 10 10
build/core/paintman_process square.cel patch.cel line-color --color64 4567abcd23451234 --whole-vector 0 --color-rect 10 10 10 10
build/core/paintman_process patch.cel patch.png render
```

两份输出的 `changed_records` 都是 1。整面改色后仍只有一个面，局部改色后有两个面。每通道 8 位时，局部范围内的像素 `(12,13)` 变成 RGB `12 23 AB`，范围外的 `(9,13)` 仍为红色。原面完全不透明，`AAAABBBBGGGGRRRR` 开头的 `4567` 不会改变这一点。见[命令行测试](../../../tests/process_cli_contracts.cpp)。

[`LineColorSettings::whole_vector`](../../../include/retas/line_color.hpp) 在 C++ 中默认为 0，[命令行](../../../src/cli/process.cpp)默认为 1。`--color-rect x y width height` 采用图层局部像素坐标，省略时覆盖整个图层。C++ 接口也接受尺寸与图层一致的只读 `BinaryMask`。工具保留文档当前选区。

| 目标 | 整个对象 | 局部切分 |
|---|---|---|
| 线条 | 按原始曲段和保存的 LC、MC 包围框检测，给命中的 LC 写入输入 RGB 和透明度 `FFFF`。 | 切分为内外连续段，只修改内部颜色。切分需要 Vert-Line 拓扑或 Paint、Select 的 Border。 |
| 纯色面 | 按带孔区域检测。替换 RGB，保留全部 16 位透明度，包括零。 | 将边界复制到图中，每个选中区域只修改当前平面的第一个面，保留继承的透明度。 |
| 渐变或纹理 | 解除旧材质，将面改成不透明纯色。 | 只解除选中部分的材质。仍有其他面使用时保留原材质。 |

[LCOL](../../../src/tools/line_color_tool.cpp) 接受纯线 `0x21110001`、`0x21120001`，Vert-Line `0x21210001`，以及上色平面 `0x22100001`、`0x22100002`。Vert-Line `0x21220001` 可以作为同级平面，不能作为当前改色目标。改面需要 Paint 或 Select 图层。改线也接受 Line、Vert-Line 或 Temp 图层。图层必须可见、空闲，采用普通模式、不透明度 100、位深 32 或 64。当前平面必须可见、已解码、无位图，宽高及位深为零，分辨率为图层的 16 倍。当前平面自身的忙碌标志不影响 LCOL。即使未命中或写入同色，隐藏的同级平面也参加[输出检查](../../../src/vector/vector_tool_output_admission.cpp)。

[线条切分器](../../../src/vector/edit/vector_line_color_cut.cpp)先保存原始 LC 顺序。它用四条弦估计弧长，以 Float32 累加参数，在内外状态切换后前进四个采样步长，末端不额外采样。选择值为零时反向遍历切分结果。切分器按同一参数分割宽度曲线，保留重复节点的顺序，修复相关环侧和端点，将剩余线插在源线之前，将选中段追加到末尾。未触及的 SC 保留原标识。

[面切分器](../../../src/vector/edit/vector_line_color_face_cut.cpp)为矩形构造四个模型，或沿蒙版采样生成轮廓。它先创建临时外部区域，在没有上色平面映射的情况下复制几何，整合相交边界并合并外部区域。改色后重新读取材质列表，再消去等价相邻区域间的边界，防止已释放材质重新出现。选中区域缺少目标面时，可能只改变拓扑。

`apply_line_color_tool` 编辑 `DocumentData`。调用 `execute_line_color_tool` 前须结束浮动、变换、画框和消失点会话。已存损伤范围面积为正时记录一次撤销，即使颜色未变。各边除以 16 向零截断，再向外扩两像素。只改变存储而损伤范围为空时保留双向历史。`changed_records` 统计值发生变化的记录，`changed_pixels` 始终为零。见 [LCOL 撤销与切分测试](../../../tests/vector_line_color_tool_contracts.cpp)。

## 按保存的颜色选择

对已打开的 `retas::Document`，以下函数在当前平面选择不透明红色。应用中的矢量偏好决定生成位图还是标记对象。返回值表示命令是否获准执行，允许没有匹配对象的情况。

```cpp
#include "retas/selection_color.hpp"

bool select_red(retas::Document& doc) {
    return doc.select_color(retas::SelectionColorCommand::Color,
                            {65535, 0, 0, 65535}, "Select red");
}
```

[`Document::select_color`](../../../src/document/document.cpp) 要求当前图层和平面可见，排除带 `0x40000000` 的辅助图层。`ColorSpace` 还排除模式 4 的平面。忙碌、选中和运行时可操作标志不参与查询。命令先记录选区，再结算浮动内容，随后重新确定目标。矢量平面使用 `application_vector_selection_flags.value_or(region_selection.vector_flags)`。第 0 位置位时生成位图，为零时标记对象。

| 命令 | 命中条件 | 已有选区 |
|---|---|---|
| `Color` | LC 的 Color64 完全相等，或面第 0 位置位且 Color64 完全相等 | 替换 |
| `NotColor` | LC 颜色不同，或面的第 0 位为零或颜色不同。包含渐变和纹理。 | 替换 |
| `ColorAdd` | 与 `Color` 相同 | 添加 |
| `ColorSpace` | LC 颜色、纯色、任一渐变色标或有存储的纹理像素超出 YIQ 限制 | 默认替换，`additive_space=true` 时添加 |

相等判断包含透明度，即使其值为零。线条使用 LC 自身的颜色，与平面的 Common 颜色无关。只有面的材质类型恰为 2 或 4 时才读取材质 ID。未知奇数类型加载后可能与零颜色匹配。空材质无法命中 `ColorSpace`。任一材质样本命中都会选择整个面。色标位置、渐变轴和纹理变换均不参与判断。

[`outside_space`](../../../src/document/selection/selection_color_math.hpp) 忽略参考色和完全透明的样本。字节和 16 位通道分别用 Float32 系数 `0x3b808081` 和 `0x37800080` 归一化 RGB。每个乘积先舍入为 Float32，再用 Float32 系数按 binary64 精度计算下式。

$$
\begin{aligned}
Y &= 0.299r + 0.587g + 0.114b \\
I &= 0.596r - 0.275g - 0.321b \\
Q &= 0.212r - 0.523g + 0.311b \\
C &= \sqrt{I^2+Q^2}
\end{aligned}
$$

满足 $Y+C>1.05$ 或 $Y-C<-0.2$ 即命中。线条、纯色面和色标使用完整透明度，纹理转成 32 位后使用高字节。因此透明度 1 在渐变色标中有效，在 64 位纹理像素中变成零。[选区扫描](../../../src/document/selection/selection_vector_color.cpp)接受 1、2、8、16、24、32、64 位稀疏图像，跳过缺失图块及逻辑边界外的填充字节。

## 区分位图覆盖与对象标记

两个[选区函数](../../../include/retas/selection_color.hpp)都保持输入不变。替换时清空原点、范围、位图和指示缓存，保留载体尺寸、DPI 和矢量偏好。添加时保留已有覆盖范围及原点。因此未命中时，替换会清空选区，添加则保留原覆盖范围。

### 位图选区

`select_vector_color_bitmap` 按页面尺寸和 DPI 创建一位临时图像。对每条命中的 LC 或区域外环包围框，先以 binary64 计算 `layerDPI / planeDPI`，将各边乘以该比例并向零截断，再加 `layerOrigin - selectionOrigin`。裁剪到平移后的页面和临时图像范围，并在 256 像素块边界分段。绘制几何采用每像素 16 个原始单位和整数平移，不再叠加平面位置。

- 按正序绘制线条，包含右端点。透明度非零时将覆盖的位置设为 1，后画的全透明线条可以将其清零。`minimum_width=true` 使用 Float32 位模式 `0x4119999a`，约为 9.6 个原始单位。已存包围框和端点轮廓仍然生效。
- 面按带孔的原始区域填充，不含右端点。材质一旦命中，其透明度和纹理图案都不会再遮挡选区。
- 紧包围框决定逻辑范围。实际复制还要裁剪到保留的载体。载体较小时，可能范围非空却读不到选中位。例如将 128 × 256 的源复制到 128 × 512 的载体，替换时末行游标前进会在 `(0,1)` 留下第二个空块。对活动蒙版做添加时按位或，本例只需 `(0,0)`。见[位图测试](../../../tests/selection_vector_color_contracts.cpp)。

### 对象选区

`prepare_vector_color_primitive_selection` 返回候选文档、指示状态和选区。匹配 LC 的每个 MC 都会加上 `0x10000` 标记。面命中时只标记面本身。没有成员的线仍可计为命中，没有区域的面也能被标记。扫描无需采样几何或创建页面大小的图像。

平面汇总值 `common.flags[3]` 反映本轮扫描结果。图层汇总值对所有子平面的汇总值取逻辑或，包括隐藏平面。因此添加未命中时，可能保留 MC 的标记，却清空所属平面的汇总值。获准的扫描即使没有命中，也会返回 `active=true` 和 `redraw=true`，结束时不再按几何刷新。见[对象标记测试](../../../tests/selection_vector_primitive_contracts.cpp)。

## 刷新指示标记与回放选区

[刷新指示标记](../../../src/vector/vector_indication.cpp)时，若 `vector_indication_active` 为真，先清除旧标记。仅访问已有汇总标记的图层和子平面链。线平面清除相连 MC 的标记，上色平面清除列表中面的标记，两者都重置平面汇总值。Shape 和 Ruler 只清除各自的扩展记录标记，保留平面汇总值。所有访问过的图层都清空图层汇总。孤立记录以及全局状态未激活时的标记会保留。

选区为空或第 0 位置位时，清理后便停止。否则，先统计已选中、可见且空闲的图层，再检查类型和 `runtime_operable`。候选只有一个时，子平面需已选中且可见。候选有多个时，子平面可见即可。只有可操作的图层才能获得新标记。[CEL 加载器](../../../src/io/cel/native_cel.cpp)对 Paint 启用该操作，对加载的 Line、Vert-Line、Select、Shape 和 Ruler 关闭它。新建元素默认启用。

| 标志 | 几何测试与标记 |
|---|---|
| `0x100 + 0x10` | 先检查 LC 包围框，再逐个检测 MC。整平面也检查包围框。优先于 `0x20`。 |
| `0x100 + 0x20` | 检测整条 LC 并标记成员。整平面跳过几何测试。 |
| `0x200` | 检测区域并标记面。 |
| `0x100 + 0x40` | 检测区域，标记外环和孔洞上属于有效 LC 的 MC。LC 所在的线平面须被选中，可以隐藏，也会设置其平面汇总。 |
| `0x400` | 标记尺规或形状的扩展记录。尺规使用自身线条。形状使用所引用的第一个面所属的区域，缺少该面时回退到自身线条。 |
| `0x4` | 要求完全包含。 |

[冻结的线条选区](../../../include/retas/vector_line_selection.hpp)对 Mask 和 VectorIndicated 都读取实际位图。包围框使用 `16 * documentDPI / carrierDPI`。面模板的几何使用 `topologyDPI / carrierDPI`。这两个比例相互独立。例如文档为 144 dpi、位图为 72 dpi 时，包围框中每个蒙版像素对应 32 个原始单位。只有省略位图 DPI 的模板路径才将比例限制为 4 或 16。拓扑归 Border 或持有区域的形状平面所有。当文档和选区载体均为 144 DPI 时，原始坐标从 `(16,16)` 到 `(48,48)` 的方形，在拓扑 DPI 为 2304 时命中蒙版位 `(2,2)`，为 576 时则未命中。见[指示测试](../../../tests/vector_indication_contracts.cpp)。

[显式清除与刷新](../../../include/retas/vector_indication.hpp)返回新的全局状态。旧状态活动或本轮有新命中时请求重绘。Document 的对应方法保留画稿修改标志和历史栈。`set_region_selection` 只设置选区。`select_region` 通常记录一项选区历史并刷新指示，即使覆盖范围没有变化。

[选区回放](../../../tests/selection_indication_history_contracts.cpp)恢复覆盖范围，并按当前画稿和偏好重新计算标记。状态 4 转为 Mask，丢弃缓存图。载体尺寸一致时保留实时 DPI。成对的位图编辑使用已准备的存储。撤销浮动位移时先恢复偏移再恢复选区，重做时先恢复选区。[颜色命令](../../../tests/selection_color_command_contracts.cpp)将选区和浮动结算编成一组，单独编辑选区不改变画稿修改标志。

[`prepare_live_floating_capture`](../../../src/document/selection/floating.cpp)先按已有标记转移内容，再对剩余画稿刷新一次，即使没有转移出内容也会刷新。Paint 在筛选线和面类别前绑定来源，因此没有浮动内容也可能有源图层历史项。[历史管理器](vector-paint.zh.md)先把恢复的内容同步到基线，再刷新指示。同步调用期间应保持借用的文档、蒙版和共享存储稳定。来源检查可拦截过期结果，无法提供互斥。无效引用、存储超限、已检测到取消或候选过期时不会发布结果。
