# 填充、改色和清除矢量画稿

[English](../../reference/vector-paint-commands.md) · [文档索引](../README.zh.md)

在 STAR 的 DGA 画稿上，选择矩形选区工具。在[工具属性](../../../src/studio/app/inspector.cpp)中将[矢量线条](../../../src/studio/app/selection_ui.cpp)设为**只选区域内的部分**，框住笔画中段，执行**编辑 > 清除选中区域**。两端会保留下来。要改为整条处理，见[选区设置](selections.zh.md)。

[STAR 清除命令](../../../src/studio/app/drawing_tools.cpp)使用当前画稿及勾选的目标。单个 DGA 作画平面上的局部切除可以通过[带空间索引的笔画队列](../../../src/studio/project/gesture.cpp)执行。选择整条时，程序在私有副本上标记笔画。[手势测试](../../../tests/studio/gesture.cpp)检查切除一条笔画时其他线条的相对顺序，以及撤销后原始顺序的恢复。

STAR 的[区域填充和渐变工具](../../../src/tools/process_area.cpp)写入可编辑位图。要修改 [CEL 面材质和线条记录](vector-paint.zh.md)，可使用以下核心命令。要按笔刷范围局部改色，或给碰到图层局部矩形的整个对象换色，见 [`line-color`](vector-color.zh.md)。

## 在 CEL 上试用命令

在仓库根目录运行以下命令，假设核心构建目录已配置为 `build/core`。输入需要一个含可见 `0x22100001` 平面的 Paint 图层。第一例要求面已标记且平面带有范围标记。最后一例假设图层 0 和平面 0 指向上色目标。各命令读取同一个输入，分别保存输出。

```sh
cmake --build build/core --target paintman_process
build/core/paintman_process paint.cel filled.cel vector-fill --color64 4567abcd23451234 --vector-app-flags 0
build/core/paintman_process paint.cel recolored.cel vector-change-gray --color64 4567abcd23451234
build/core/paintman_process paint.cel cleared.cel vector-clear --vector-app-flags 513 --selection-all --layer 0 --plane 0
```

以[四矩形样本](../../../tests/vector_paint_menu_cli_fixture.hpp)为例，Fill 把四个面全部写成 `4567ABCD23451234`。ChangeGray 将纯色面改为 `1234ABCD23451234`，其余三个面改为 `FFFFABCD23451234`。两条命令都释放了无人使用的渐变和纹理。Clear 返回 `erased_faces=4`、`erased_lines=0`。

| [命令行选项](../../../src/cli/process.cpp) | 用法 |
|---|---|
| `--color64` | Fill 和 ChangeGray 必填的十六进制 `AAAABBBBGGGGRRRR` |
| `--layer`、`--plane` | 下标从零开始，默认使用当前目标。显式指定时也将相应 `common.flags[2]` 置位，保留其他选择，不设置 `flags[3]`。 |
| `--selection x y width height`、`--selection-all` | 二选一，按文档像素指定矩形或选择整页。省略两者时以空选区开始。 |
| `--vector-app-flags` | 十进制无符号 32 位值。Fill 和 ChangeGray 默认为 1，Clear 默认为 512。 |
| `--vector-target-enabled` | 默认为 1，允许操作该目标。设为 0 会拒绝请求。 |

命令行程序以原子方式保存已接受的结果，即使操作没有改变字节。解析、目标检查或输出验证失败时，已有目标文件保持原样。另一个命令 `clear` 通过[文档分派接口](../../../include/retas/clear_menu.hpp)处理位图和矢量目标。`vector-clear` 直接操作当前矢量图层。

## 选择命令和范围

| 命令 | 当前平面和所属图层 | 作用 |
|---|---|---|
| `EDIT_FILL` / `vector-fill` | Paint 或 Select 图层上的 `0x22100001` 上色平面 | 填充已标记的面，或从选区复制新面 |
| `EDIT_CHANGEGRAY` / `vector-change-gray` | Paint 或 Select 图层上的两种上色平面和四种线平面。Line `0x22100000`、Vert-Line `0x24400000` 或 Temp `0x20000200` 图层上的 Vert-Line 平面。 | 给已有的面、整条笔画或选中的连续线段改色 |
| `EDIT_CLEAR` / `vector-clear` | Paint 按类别分派。Select、Line、Vert-Line 和 Temp 操作符合条件的线平面。 | 删除面、分离线段或重置线平面 |

核心检查已解码的矢量数据，要求图层宽高为正、位深为 32 或 64。上述 CEL 编辑要求子平面宽、高、位深均为零，分辨率为 `ownerDPI * 16`。面转移使用同一网格上的 Border。隐藏的同级平面也参加检查。[输出检查](../../../src/vector/vector_tool_output_admission.cpp)还会验证编辑后图层的几何和剩余材质。仅通过目标查询无法保证结果能渲染。

| 选区状态 | 按空间处理面时使用的几何 | 线条使用的实际范围 |
|---|---|---|
| 0 Cleared | Fill 只能使用标记。第 0 位置位时，ChangeGray 处理全部，Clear 拒绝执行。 | 无活动范围 |
| 1 FullPlane | Fill 和 ChangeGray 取整个选区载体。Clear 先重置或标记。 | ChangeGray 使用已存矩形，Clear 优先执行整平面操作。 |
| 2 Rectangle | 构造矩形选区图 | 已存矩形 |
| 3 Mask | 沿实际位图描出临时选区图 | 实际位图 |
| 4 VectorIndicated | 通过 [`FrozenVectorToolSelection`](../../../include/retas/vector_tool_selection.hpp) 提供实际缓存的 Select 图 | 即使已有缓存，也使用实际位图 |

按空间处理时，用四个严格不等式比较选区包围框和图层范围。只接触边缘算未命中，完全位于内部的零宽矩形则可能通过。同 DPI 下，矩形边转换到原始坐标的公式为 `16 * (edge + selectionOrigin - ownerOrigin)`。[线条蒙版](../../../src/vector/vector_native_mask_scope.hpp)使用比例 `16 * documentDPI / carrierDPI`。只有与已存包围框的交集面积为正时，才缩小位图有效范围。两者分离、相切或交集退化时，仍使用位图原有的有效范围。

## 填充与改色

[`VectorFillMenuRequest`](../../../include/retas/vector_fill_menu.hpp) 携带操作、Color64、`app_flags` 和 `owner_enabled`。两条命令都要求当前图层和平面可见，忙碌标志不参与判断。第 0 位为零时，Fill 要求 `plane.common.flags[3]` 有效，只处理标记为 `0x10000` 的面。ChangeGray 在平面汇总标志有效时使用标记，否则处理整个平面。第 0 位置位且选区有效时，两条命令都按空间覆盖范围处理。

[Fill](../../../src/vector/edit/vector_fill_menu.cpp) 允许图层及目标平面使用模式 1 或 4，不透明度为 100。它写入输入的全部四个通道。只有目标平面处于模式 4 时，才将输入转为不透明灰色，其他已存颜色保持原样。代码对 16 位通道执行 `(4897ull * r + 9611ull * g + 1876ull * b) >> 14`。输入 `4567ABCD23451234` 得到 `FFFF2DCD2DCD2DCD`。

ChangeGray 使用普通模式，保留输入的 RGB。线条以及由渐变或纹理改成纯色的面都会写入 `FFFF` 透明度。已有纯色面保留原透明度，包括零。两种操作都将材质类型设为 1，保留高位标志，并沿第一个匹配的反向引用解除旧材质。最后一个使用者释放材质及其独占色标。

- **按范围处理面。** Fill 在私有副本上给选区的平面 0 上色，再[映射到目标平面](../../../src/vector/edit/vector_fill_menu_transfer.cpp)。ChangeGray 使用空平面映射复制边界，只给每个选中区域内属于目标平面的第一个面改色。空白区域仍为空白。两者最后都整理一次区域。选区面列表为空时跳过转移。
- **按标记处理线条。** 一个模型曲线被标记即可选中整条线。[直接改色](../../../src/vector/edit/vector_gray_line_direct.cpp)会按连续相同的标记分段，除非设置了 `0x20`。标记 `0,1,1,0` 得到 `[0]`、`[1,2]`、`[3]`，只有中段改色。设置 `0x20` 后，四个模型仍在同一条线上，一起改色。分段保留线宽和成员方向，重建接点并释放源线条。
- **按范围处理线条。** [切分器](../../../src/vector/edit/vector_gray_line_spatial.cpp)对每条原始线条遍历一次，在交点处分段并给选中段改色。它同步更新共用边界引用，保留面材质。纯线切分需要 Paint 或 Select 的 Border。普通 Line 和 Vert-Line 图层的子平面必须全部为 Vert-Line。Temp 当前平面为 Vert-Line 时允许存在同级纯线平面。

## 清除面与笔画

[`VectorClearMenuOptions`](../../../include/retas/vector_clear_menu.hpp) 提供 `runtime_enabled` 和 `application_flags`。图层必须启用、可见且已选中。当前平面决定可用操作，[收集器](../../../src/vector/edit/vector_clear_menu.cpp)可按文件顺序处理多个符合条件的同级平面。当前平面处于模式 4 时拒绝请求。

对 Paint 图层，目标平面必须可见、已选中且 `flags[0] != 1`。忙碌值为 2 仍符合条件。第 0 位为零时图层必须具有 `flags[3]` 标记，置位时必须有活动选区。只清除面要求当前为上色平面。清除纯线或同时清除两者，可从上色平面或纯线平面开始。下表为 Paint 图层的十进制命令行参数。

| `--vector-app-flags` | 矩形或蒙版选区 | 使用 `--selection-all` |
|---|---|---|
| 512 / 513 | 512 按面标记选择区域，513 将选区转换为区域。 | 标记所有符合条件的面，再按区域删除。 |
| 256 / 260 | 任一 MC 有标记就删除整条线。 | 标记 MC 并分离非空线条。 |
| 272 / 276 | 剪掉已标记的 MC，每段连续未标记部分成为一条新线。 | 同样重置纯线。 |
| 257 / 273 | 有一部分命中即可切除选中段。 | 同样重置纯线。 |
| 261 / 277 | 需先判定整条线都在范围内，再切除选中段。 | 同样重置纯线。 |
| 768 / 769 | 768 先删除标记区域中的面，再剪除已标记的 MC。769 在两个阶段共用转换出的区域。 | 标记两类对象，先删面后分离线条。 |

**按区域删面。** 区域内任意一个面被标记就选中该区域，隐藏平面上的面也算。[分组删除](../../../src/vector/edit/vector_grouped_face_delete.cpp)随后删除该区域中属于目标平面的所有面，不再逐面检查标记。若符合条件的平面数等于上色平面总数，就删除区域内的全部面。总数包括隐藏平面。按空间清除只复制几何。选区图不存在时跳过转换，状态 4 有真实但为空的图时仍合并外部区域。

**切分纯线。** FullPlane 保留空 LC，最终修复也涵盖带有标记面的区域。[按标记修剪](../../../src/vector/edit/vector_pure_marked_trim_clear.cpp)将保留的开头部分追加到列表末尾，后续保留段插入源线条之前，并在标记切换处重建下一段的端点。[按点切分](../../../src/vector/edit/vector_pure_line_clear.cpp)从逻辑起点开始，在连续模型之间传递内外状态，选择值为零时反向遍历。即使整条线先通过包含测试，蒙版孔洞仍可能留下残段。[联合清除](../../../src/vector/edit/vector_combined_clear.cpp)共用一个 Border，两个阶段结束后只修复一次区域。`0x4` 和 `0x10` 不改变联合操作。

### 其他图层类型

这些图层不用高位 `0x100` 和 `0x200` 选择类别。子平面必须可见且已选中。第 0 位为零时还要求子平面自身带有 `flags[3]`。忙碌标志不参与判断。处理顺序依次为整平面、空间切分（第 0 位）、按标记修剪（`0x10`）、按标记整条清除。只有空间切分使用 `0x4` 要求完全包含。

| 图层 | 行为和历史 |
|---|---|
| Select | 当前为上色或纯线平面时，只编辑同级纯线。只有上色平面的图层没有可处理的线。FullPlane 连空 LC 也释放，并清空 `MC.line`。局部操作保留共享几何、材质和标记。不修复区域，也不生成纯线历史项。 |
| Line 和 Vert-Line | [FullPlane](../../../src/vector/edit/vector_line_fullplane_reset.cpp) 释放所属模型、剩余顶点和线条。[按点切分](../../../src/vector/edit/vector_ordinary_vert_clear.cpp)先以选择值 1 复制外侧连续段，再释放原线。整条清除会释放每条已标记的线。配对修剪将切口延伸到其他可见线条的交点，未标记线也参与。两条线共用同一端点 ID 时不计该交点。 |
| Temp | FullPlane 可同时重置两种子平面。纯线只释放 LC 和成员关系，Vert-Line 则完整重置。撤销只恢复已收集的 Vert-Line 内容。其他范围下，符合条件的纯线列表若非空就会拒绝操作，因为 Temp 没有 Border。 |

## 判断损伤范围和撤销结果

`performed` 表示发生写入、删除、笔画命中或重置。`storage_changed` 反映实际改动，包括拓扑和分配器状态。`erased_lines` 统计被释放的原始 LC 标识。局部切除纯线时计数可以为零，同样的切口在 Vert-Line 上会释放原线。`history_required` 表示清除操作是否需要记录，`history_recorded` 表示是否已写入历史。

| 操作 | 写入历史的条件 | 像素损伤范围 |
|---|---|---|
| 填充或改色 | 原始 `context_dirty` 面积为正，包括写入相同颜色或仅改变拓扑的切分 | 实际写入时将 `changed_bounds` 各边除以 16 向零截断，四周扩两像素，再加图层原点。 |
| Paint 清除 | 通过范围粗测的每次有效操作，包括没有目标平面或没有删面的情况 | 合并 `immediate_dirty` 和 `context_dirty`，各边除以 16 向下取整，右边和下边加一，再平移。 |
| Vert-Line 清除 | 至少一个符合条件的 Vert 平面，且为 FullPlane 或实际范围面积为正。撤销窗口包含新旧笔画的包围框。 | 同 Paint，合并范围并向下取整。 |
| Select 纯线或只重置 Temp 纯线 | 写入改动时保留撤销和重做栈，不添加清除历史项。 | 使用直接损伤范围，各边除以 16 向零截断，只在右边加一，再平移。 |

[Vert-Line 历史收集器](../../../src/document/vector_draw_history.cpp)沿 LC 引用捕获依赖。FullPlane 删除的孤立几何在撤销后仍然不存在。恢复的笔画使用接收平面的当前颜色。Paint 清除若在区域修复时改变了存储，可从新旧图形扩出原本为空的历史窗口。见[上色历史回放](vector-paint.zh.md)。

`apply_vector_fill_menu` 和 `apply_vector_clear_menu` 直接编辑 `DocumentData`，不写历史。对应的 `execute_vector_fill_menu` 和 `execute_vector_clear_menu` 函数在 `Document` 上创建一次性会话。应先结束浮动、变换、画框和消失点编辑，并保持文档和借用输入稳定。会话冻结源数据和蒙版，发布前再次检查，过期或取消的结果会被丢弃。`finish` 和 `cancel` 都会结束会话。

[文档级清除](../../../src/document/document.cpp)还会按当前偏好刷新指示标记，即使范围粗测未命中也是如此。未命中时运行时版本计数递增，选区和双向历史保持不变。直接调用底层函数会略过这次刷新。可核对[填充](../../../tests/vector_fill_menu_contracts.cpp)、[联合清除](../../../tests/vector_menu_combined_clear_contracts.cpp)、[Select](../../../tests/vector_select_active_paint_clear_contracts.cpp)、[Vert-Line](../../../tests/vector_menu_vert_clear_contracts.cpp)和[命令行](../../../tests/process_cli_contracts.cpp)测试。
