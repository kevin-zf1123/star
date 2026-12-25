# 绘制、修正和擦除矢量笔画

[English](../../reference/vector-strokes.md) · [文档索引](../README.zh.md)

先确定要保留什么。作画平面保存可编辑的笔画，Paint 平面保存由曲线围成的色面 Face。在同一 Paint 图层里，Pure Line 平面可以把轮廓保留为线条，同时与区域共享边界。[路径模型](vector-paths.zh.md)介绍平面类型和坐标。

## 试画一笔带压感的线

在仓库根目录运行，确保 PATH 中能找到 [`paintman_process`](../../../cmake/CommandLine.cmake)。[输入文件](../../../tests/fixtures/vector_brush_pressure/initial.d32-paint-paint1.cel)是一张 32 × 32 的 Paint 画稿。命令会在临时目录中写出新文件。

```sh
out=$(mktemp -d)
paintman_process tests/fixtures/vector_brush_pressure/initial.d32-paint-paint1.cel \
  "$out/red.cel" vector-brush-stroke --color64 ffff00000000ffff \
  --pen-px 4 --pattern 1 --interval 15 --pressure-on 1 \
  --brush-sample 0 8 .9 --brush-sample 4 8 .25 \
  --brush-sample 8 8 1 --brush-sample 16 8 .8
```

首个样本按下，最后一个样本松开。[命令行测试](../../../tests/process_cli_contracts.cpp)中，这次手势的 `performed` 和 `history_recorded` 都为 true。关闭采样平滑时，第一次移动记录上一点，首个实际输出点位于原始坐标 `(128, 128)`，压力为满值。即使输入的末点压力为 0.8，普通压感笔画也会在松笔点 `(256, 128)` 收到零压力。[测试数据](../../../tests/vector_brush_pressure_fixture.hpp)中，圆头对应的转换范围为 `{96, 96, 259, 157}`。

对 DGA 作画层，使用 `stylos-pen` 和 `stylos-erase` 调用 Stylos 工具。STAR 另有[交互绘图路径](../../../src/studio/project/gesture.cpp)。满足条件时，钢笔会随输入更新笔尖附近的几何。[作画空间索引](../../../src/tools/vector/drawing_index.hpp)让线修正和橡皮能够查询附近的曲段，取出相连的线条进行编辑，再写回替换结果。[手势测试](../../../tests/studio/gesture.cpp)会比较增量更新的索引和重建索引，并检查 DGA 重开及撤销重做。

## 选择工具和目标平面

| 工具 | 作画层的 Vert-Line 子平面 | Paint 或 Select 的 Pure Line 子平面 | Paint 或 Select 的 Paint 子平面 |
|---|---|---|---|
| [直线或曲线](../../../src/tools/vector/vector_line_curve_tool.cpp) | 写入线条及其颜色、宽度、起收笔和端点记录 | 将临时线条转入 Border，颜色设为不透明 | 此操作请选线条子平面 |
| [形状](../../../src/vector/vector_shape_line.cpp) | 只画轮廓 | 将轮廓转成 Line | 生成填充色面、环形描边或两者 |
| [折线](../../../include/retas/polyline_tool.hpp) | 启用创建线条，保留中心线 | 转入线条并修复受影响的区域 | 填充闭合路径，或沿轮廓描边并按需填充 |
| [矢量笔刷](../../../src/tools/vector/vector_brush_stroke.cpp) | 使用作画钢笔 | 选择 Paint 子平面 | 将笔刷遮罩转成色面 |

画布手势见[绘图工具](drawing-tools.zh.md)。[命令行](../../../src/cli/process.cpp)可以用 `--layer` 和 `--plane` 指定目标。直线、曲线、形状和折线使用图层内的原始坐标。视图无变换时，笔刷和橡皮的样本使用文档像素，压力须为 0 到 1 之间的有限值。单个样本表示点按。

例如在可见、未锁定的 Vert-Line 子平面上，下面的命令用 2 px 笔宽从图层内的 `(8, 8)` 画到 `(20, 12)`。选区用文档像素表示，移动图层会改变最终保留的部分。

```sh
paintman_process drawing.dga selected.dga line --start-raw 128 128 \
  --end-raw 320 192 --pen-px 2 --selection 0 0 16 16
```

在 Paint 子平面上，[形状轮廓](../../../src/vector/vector_shape_outline.cpp)用原始半径分别加减截断后的半宽。两个内半径都大于 4 个原始单位才会留出内部区域。椭圆由八个二次曲段构成。[折线填充](../../../src/vector/vector_polyline_paint.cpp)会闭合路径，可以填充自交路径的两个叶瓣。[折线描边](../../../src/vector/vector_polyline_outline.cpp)可以保持开放，使用四倍分辨率的单比特遮罩。最小线宽选项作用于该遮罩，保存的 Line 宽度不变。

## 按输出类型绑定选区

直线、曲线、形状和折线在状态 0（已清除）和 1（整个平面）时跳过裁剪。其余状态按目标选择要冻结的选区。

| 选区 | 线条用 [`FrozenVectorLineSelection`](../../../include/retas/vector_line_selection.hpp) | 色面用 [`FrozenVectorToolSelection`](../../../include/retas/vector_tool_selection.hpp) |
|---|---|---|
| 2，矩形 | 保留未裁剪的矩形 | 构造四条边界 Model |
| 3，遮罩 | 保留实际位图、已分配块及位图 DPI | 沿有效范围追踪轮廓，精度为 32，最大垂距为 200 |
| 4，矢量指示 | 提供实际位图 | 用 `freeze_cached_vector_tool_selection` 传入已有的 Select 图形和原点 |

状态 4 或遮罩密度不同于文档时，显式传入冻结选区。[裁剪线条](../../../src/vector/edit/vector_line_selected_copy.hpp)会把选中的连续部分复制到作画子平面，或先提取，再转成 Pure Line。Paint 先让生成的图形与选区相交，再用工具颜色转入选中的区域。曲线本身可能完全落在选区内，而保存的控制点包围框超出选区。曲边缺失时可对照[选区绑定测试](../../../tests/vector_tool_selection_binding_contracts.cpp)。

## 控制笔刷间距和颜色

原生笔刷在宽、高和 DPI 都为图层四倍的单比特遮罩上盖硬边笔印。有符号参数 `--pattern` 为 1 时用圆形，其他值都用方形。正的 `--interval` 表示间距占压感缩放后直径的百分比。零或负数会在整数路径上的每个候选点盖印。压感缩放后的半径最小为两个遮罩像素，计算间距时使用限制前的直径。

开启 `--sampling 1` 后，输入处理会平均最近最多五个点及其压力，并多保留一个输入包。1 到 20 级控制曲线拟合。在原始缩放比例下，精度为级别的平方，最大垂距为 `64 + 8 * accuracy`。随后[轮廓追踪器](../../../src/vector/geometry/vector_mask_contour.hpp)用 8 和 50 处理笔刷轮廓。孤立的小笔印可能无法形成可用轮廓。

使用 `--mask-mode 1` 时，按下处的第一个 Face 提供比较颜色。未命中时取透明零值。命中渐变或纹理时，本笔跳过按颜色匹配。同一平面上匹配的纯色 Face 可以原位替换。目标位置没有 Face 时，采集到的透明度为零才允许创建。即使没有颜色被替换，几何仍可能改变。

Color64 排列为 `AAAABBBBGGGGRRRR`。模式 4 的 Paint 子平面保存白色，透明度按请求的 16 位通道值计算为 `(4897*R + 9611*G + 1876*B) >> 14`。其他受支持模式保留请求的颜色。输入包、遮罩和生成的色面见[笔刷测试](../../../tests/vector_brush_stroke_contracts.cpp)。

## 调整线宽、连接端点或平滑轮廓

下面的命令用于有可见、已标记、未锁定线条子平面的作画层，只缩放命中线条的选中部分。矩形参数依次为图层内的 x、y、宽和高，单位为像素。

```sh
paintman_process drawing.dga thinner.dga line-width --width-type div \
  --width-factor 0.8 --width-whole 0 --width-rect 10 4 40 20
```

### 线宽

Mult 和 Div 都乘以给定倍率。这里的 0.8 表示保留原宽度的 80%。成功编辑时可能同时返回 `performed=true`、`history_recorded=true` 和 `changed_pixels=0`。[`execute_line_volume`](../../../include/retas/line_volume.hpp) 在图层范围中按整条线处理，并保留当前选区。指定矩形或遮罩用 `execute_scoped_line_volume`，按文档选区和指示标志操作用 `execute_line_volume_menu`。当前平面是色面时拒绝执行，同级已标记的色面平面会跳过。

| 整线操作 | 保存的变化 |
|---|---|
| 首个 Model 为固定宽度时加宽或减细 | 每像素对应 8 个原始半宽单位。减细时至少保留一个原始单位 |
| 首个 Model 为可变宽度时加宽或减细 | 原始半宽增量除以基础半宽后，更新节点倍率。减细时负值归零。加宽后最大倍率超过 5 时，整体缩放倍率并补偿基础半宽 |
| Mult 或 Div | 将基础半宽乘以倍率 |
| Const | 设置基础半宽，把所有成员设为固定宽度并释放宽度节点 |

局部编辑可能把固定宽度的线条转为可变宽度。原生采样会在节点参数间隙内插入新节点。[线宽实现](../../../src/tools/line_volume.cpp)也可通过 `LineVolumeSettings::Sampling` 选择只用已有节点，或沿笔画做过渡。应用宽度后会重建端点描述和包围框。基础半宽 24、倍率 0.5、整线加宽 1 px 时，Win32 配置存入 `0x3f555555`，Mac i386 配置存入 `0x3f555556`，因为后者先对增量取单精度再相加。[线宽测试](../../../tests/vector_width_region_contracts.cpp)核对了这两个位模式。

### 接线与平滑

- [接线](../../../src/vector/edit/vector_joint_line.cpp)依次合并重叠、闭合端点间隙、向其他线条延伸。1 px 半径对应 16 个原始单位。聚拢模式每条线选择一个符合条件的端点，把多个端点移到平均位置。同平面的两个端点可合成一条线，沿用第一条线的颜色。跨平面时保留各自的顶点 ID。只有一个端点时，先沿方向延伸，再尝试最近点。
- [Paint 或 Select 上的接线](../../../src/vector/edit/vector_joint_region.cpp)修改 Border。普通连接段保存标志 `0x41`。切分可能改变图形，却不增加连接段。[区域测试](../../../tests/vector_joint_region_contracts.cpp)检查了切分后的保存与撤销。
- [平滑](../../../src/vector/edit/vector_line_smooth.cpp)先检查原笔画是否与范围相交，再按设置扩大到整条线。显式内核接受 0 到 724 级。选择值 0 跳过转角处理，1 放宽角度检查，2 加入累计拟合误差检查。随后重新拟合相邻二次曲段，映射宽度节点并重建端点。STAR 的强度控件为 1 到 100 级。内核手势命令 `execute_stylos_line_smooth` 按松笔时的选区操作，遍历已标记的 Vert-Line 平面，包括隐藏或忙碌的同级平面。当前平面可以未标记。
- [节点标志](../../../src/vector/geometry/vector_node_flags.cpp)设置或清除 Model 实际首尾的 `0x4` 和 `0x8`。反向遍历成员也保留这一含义。即使标志原本已经符合要求，重建线条仍可能记录撤销。

在线宽和[平滑命令](../../../src/vector/edit/vector_line_smooth_command.cpp)菜单中，应用标志第 0 位开启时使用工具的整线设置。该位关闭且图层指示开启时，由 Model 标志 `0x10000` 选择已标记曲线，应用标志 `0x20` 决定是否处理整线。没有图层指示而存在活动选区时通常跳过命令。线宽还允许单独用 `0x20` 对选区内命中的整条线操作。

## 按需要保留的内容选择橡皮

| 模式 | 作画线条 | Paint 或 Select 上的 Pure Line | Paint 子平面 |
|---|---|---|---|
| 局部 Point（0） | 保留命中范围外的曲段 | 切分并分离命中的 Model，再修复区域 | 追踪遮罩、切分区域，删除选中的色面 |
| 整线 Whole（1） | 释放整条命中的线及其独占几何 | 释放 Line，由材质修复决定保留哪些边界 | 删除每个命中区域内的色面 |
| 擦至交点 Trim（2） | 扩展到交点或端点 | 按完整的 Model 成员划分连续部分 | 与整线模式相同 |

STAR 使用空间索引时，[橡皮](../../../src/tools/vector/drawing_eraser.cpp)沿相邻输入点之间的轨迹扫过原始曲线。整线和擦至交点模式保留选区边界。其他图层可以提供交点，可写目标仍由原来的目标列表决定。预览时，保留的片段仍在原有叠放位置绘制。

已有遮罩时传入 [`VectorEraserPacket`](../../../include/retas/vector_eraser_tool.hpp)。使用已映射的指针样本时，[`prepare_vector_eraser_stroke`](../../../include/retas/vector_eraser_stroke.hpp) 返回持有遮罩的对象。`packet()` 借用该遮罩，须保留原对象直到调用结束。要计入文档选区，使用 `execute_vector_eraser_stroke`。下面的命令擦除前面笔刷示例的输出。

```sh
paintman_process "$out/red.cel" "$out/cut.cel" vector-erase-stroke \
  --erase-mode point --pattern 1 --pen-px 4 \
  --erase-sample 10 4 1 --erase-sample 10 12 1
```

这个例子里，4 px 橡皮会删除一个色面。缩小到 2 px 后，删除色面数为零，仍会修改存储并记录撤销。

原生橡皮的形状参数只接受 0（方形）和 1（圆形）。方形线条擦除可以只给矩形。擦除 Paint 子平面需要实际遮罩，在 Paint 图层用四倍，在 Select 图层用一倍。`mask_scale` 用于换算边界，`mask_dpi` 表示实际分辨率，默认等于图层 DPI 乘以倍率。[区域擦除实现](../../../src/tools/vector/vector_eraser_group.cpp)判断是否选中了全部 Paint 子平面时，也计入隐藏的同类平面。

选区状态为 2 到 4 时，在操作范围内读取实际选区位图并清理工具遮罩。工具遮罩 DPI 较低时跳过清理。整数倍率为 `trunc(mask_dpi / selection_dpi)`。Paint 使用图层 DPI 的四倍，Select 使用页面或保留的临时光栅的 DPI。[清理函数](../../../src/tools/vector/vector_eraser_group.cpp)将每块已分配的目标图块分别映射回选区坐标，将裁切后的边界向零取整。如果倍率不能整除 256，边界上可能留下像素。[三倍用例](../../../tests/vector_eraser_group_contracts.cpp)中 (255, 3) 就会保留。

一倍遮罩的圆头可启用 9.6 个原始单位的最小半宽。四倍区域擦除的圆头强制采用这个下限，方头的最小半径为两个遮罩像素。DPI 相同时，开启最小线宽的四倍折线描边使用 2.4 个原始单位。区别见[遮罩测试](../../../tests/vector_bit_mask_render_contracts.cpp)。

[Stylos 橡皮](../../../src/tools/vector/vector_eraser_stroke.cpp)在按下时按平面顺序记录可见、已标记且未锁定的子平面，在松笔时读取选区。已标记的二值 Detail 平面可以和矢量笔画一起擦除。当前子平面的不透明度模式为 4 时，只有该平面参与。一次撤销会还原整个手势。

[方头间距](../../../src/vector/render/vector_square_mask_render.cpp)为压感缩放后直径的 15%。笔尖 25 px、压力 `0.8f` 时，Mac i386 先将乘积舍入为 20，再得到 3 px 间距。Win32 保留略大于 3 的值，因此短笔画可能命中不同的线。详见[手势数值测试](../../../tests/vector_eraser_stroke_contracts.cpp)和[局部与交点切分测试](../../../tests/vector_eraser_point_trim_contracts.cpp)。

## 保存前检查结果

同步的 `apply_*` 接口修改 `DocumentData`。要记录文档撤销，使用 `execute_*` 或会话入口。先结束浮动选区、变换和移动操作。调用返回前，文档、共享存储、设置和输入样本都要保持稳定。工作线程须独占访问。其他线程可以请求取消，但不可同时访问源数据。遮罩的变更计数可以发现已捕获对象的改动，线程同步仍由调用方负责。

[输出检查](../../../src/vector/vector_tool_output_admission.cpp)会按最终图形选择渲染器，校验编码后的候选结果，包括隐藏的同级平面。笔刷还可能需要准备整页图像。输入已过期、取消或校验失败时会丢弃私有候选结果。按所用操作检查它提供的字段。

| 字段 | 回答的问题 |
|---|---|
| `performed` | 是否达到工具自身的执行条件，例如笔刷产生了 Line，或区域橡皮删除了 Face？ |
| `storage_changed` | 记录、子平面列表或实际生效的分配上界是否改变？ |
| `history_recorded` | 文档是否添加了撤销项？ |
| `dirty`、`document_damage` | 笔刷和橡皮要重绘的图层内像素范围和页面像素范围分别是多少？ |
| `context_dirty` 或 `converter_dirty` | 转换影响的原始坐标范围是多少？ |

只要转换范围有正面积，即使像素相同也可能记录撤销。部分选区转入操作、笔刷和区域橡皮在范围为空时仍可写入已改变的存储，并保留原来的撤销和重做栈。矢量编辑写入的是几何，因此改变的像素数可能为零。分别核对保存的[路径](vector-paths.zh.md)和[像素](vector-rendering.zh.md)。
