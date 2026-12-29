# 直线、曲线与图形

[English](../../reference/drawing-tools.md) · [文档索引](../README.zh.md)

在 STAR 的「图形」组里可以画直线、调整曲线、逐点画折线或拖出矩形。先选好要绘制的平面。要对 CEL 或 DGA 文件重复相同的操作，可以用 `paintman_process` 的[绘图命令](../../../src/cli/process.cpp)。手绘方法见[光栅笔触](raster-strokes.zh.md)，给已有区域上色见[填充与渐变](fill-and-gradients.zh.md)。

## 放置并确定路径

| 工具 | 画布操作 | 结果 |
| --- | --- | --- |
| 直线 | 从起点拖到终点 | 一条直线段 |
| 逐点输入的曲线 | 拖出首尾两点或依次点按两端，再放置控制点 | 一条二次曲线。只有两个点时确定路径会画出直线。 |
| 逐点输入的折线 | 依次点按拐角，双击末点或选择「确定路径」 | 得到开放路径。放置三个点后，点按起点或选择「闭合」可连接首尾。 |
| 图形 | 拖出一对对角点 | 以拖动线段的中点为中心的矩形 |

逐点输入期间，单击右键可撤回最后一点。只剩一个点时，这项操作会取消路径。如果折线预设开启了点编辑，可以拖动内部顶点来移动它，点按则删除它。直线段上还可以按下插入新点。[逐点编辑器](../../../src/studio/app/point_input.cpp)用文档坐标保存辅助点。画稿、选区或目标改变后，编辑器会丢弃这些点。

在[工具面板](../../../src/studio/app/tool_orbs.cpp)里可以分别设置输入和输出。例如，将**输入处理**设为**二次曲线**，将**输出处理**设为**光栅笔**，就能用三个点画出弧线。「直接描画」可用于可见、未锁定的光栅和矢量作画层、修正层。实际使用哪种笔取决于预设的输出方式。

单色光栅平面沿用自己的线色，笔迹只改变覆盖范围。即使每个像素内有多个采样点，点笔仍按画稿像素对齐。矢量线条平面上的笔迹可以继续编辑。[路径绘制器](../../../src/tools/process_geometry.cpp)优先使用目标平面支持的原生几何绘制方式，其余可绘制的光栅平面则用图形笔刷描出同一路径。笔迹只落在当前平面，并受选区限制。

## 坐标、颜色与宽度

几何接口使用平面所属图层的局部坐标。先用文档像素坐标减去图层原点，再乘以 16。例如图层原点为 `(20, 10)`，文档中的 `(28, 18)` 就变成 `(128, 128)`。直线和曲线可以使用带小数的原始坐标。折线顶点、图形中心和半径使用整数。图形角度以度为单位。

命令行先读取 `--prefs`，再用显式参数覆盖对应值。`--pen-px` 和 `--pen-mm` 分别设置像素和毫米宽度。`--units px` 或 `--units mm` 选择使用哪一个已存值。Color64 的十六进制格式是 `AAAABBBBGGGGRRRR`，低 16 位存红色，因此 `ffff00000000ffff` 表示不透明红色。调用图形和折线接口时，先[按目标平面转换已存颜色](../../../include/retas/tool_preferences.hpp)，再构造光栅会话。直线和曲线单独接收当前颜色。

| 设置 | 默认值与用法 |
| --- | --- |
| [LineToolSettings](../../../include/retas/line_tool_preferences.hpp) | 直线和曲线共用 5 px 或 0.5 mm 的宽度。入锋和出锋默认关闭，长度各为 50 px 或 5 mm。`pattern_rect` 选择方形笔尖。 |
| [PolylineToolSettings](../../../include/retas/polyline_tool.hpp) | 默认用黑色轮廓画开放的折线。`curve` 用二次曲线连接各段，`close_shape` 连接首尾，`create_fill` 启用独立的填色步骤。 |
| [ShapeToolSettings](../../../include/retas/shape_tool.hpp) | `shape_type` 为 0、1、2 时分别画矩形、椭圆和多边形。多边形默认五个顶点，至少需要三个。默认开启黑色轮廓，关闭填充。 |
| [ShapeGeometryPacket](../../../include/retas/shape_tool.hpp) | 传入已确定的中心、两个半径和角度。调用方构造参数时处理宽高比、从中心起画和旋转约束。 |

直接向直线、曲线和折线会话传入原始点时，调用方要先算好吸附和角度约束，再清零 `magnet_on` 和 `angle_lock`。单独编辑偏好不会产生画稿历史。`line-prefs`、`polyline-prefs` 和 `shape-prefs` 分别写入对应的 PFF 字段。

原始半宽为 $H=8w_{\rm px}$ 或 $H=8\,\mathrm{dpi}\,w_{\rm mm}/25.4$，以单精度浮点数保存。5 px 宽的线对应 $H=40$。[直线材质构造器](../../../src/tools/line_curve_tool.cpp)接受 0 到 65,536 个原始单位。折线轮廓需要正宽度。入锋和出锋长度按每像素 16 个单位换算。当两者之和达到路径长度时，[曲线构造器](../../../src/vector/geometry/vector_curve_path_builder.cpp)会按比例缩短两端，并用正弦采样改变线宽。

## 从几何路径到画稿

设二次曲线的端点为 $A,E$，控制点为 $C$，则

$$
B(t)=(1-t)^2 A+2(1-t)tC+t^2 E,\qquad 0\le t\le1.
$$

控制点把弧线拉向自身。命令行 `curve` 直接接收这个点。曲线模式的折线用相邻输入点的中点连接各段，把中间的输入顶点用作控制点。转角达到 30 度时，构造器会从中间拆分。如果任一半段的弦长小于 8 个原始单位，就保留一段，并把控制点放在中点。随后再删去弦长平方不超过 16 的段。连接处角度小于 $\min(177,150+H/16)$ 度时，构造器会开始新的一组曲线段。曲线模式下，闭合只有两个点的折线不会生成曲线段。

圆头直线或曲线在向零截断前，若终点的两个坐标都严格位于起点对应坐标上下 $10^{-8}$ 个原始单位的开区间内，构造器会给终点 X 加一个原始单位。坐标很大时，浮点数计算的上下界可能重合。

普通 32 位或 64 位光栅目标需要可见且已标记，使用普通模式，文档、图层和平面的 DPI 一致。[直线渲染器](../../../src/vector/render/vector_integer_render.cpp)沿路径放置整数圆，直接覆盖命中的像素，最小直径为一像素。[方形笔尖](../../../src/tools/line_curve_square_mask.cpp)把坐标向零截断到像素，向右下方延伸，忽略入锋和出锋。在支持的 8 倍分辨率 1 位精细线平面上，直线和曲线写入细网格中的位，并按文档分辨率检查选区。

[折线](../../../src/tools/polyline_tool.cpp)和[图形](../../../src/tools/shape_tool.cpp)先填色，再画轮廓。$H<16$ 时，轮廓使用整数遮罩直接复制颜色。达到该阈值后，渲染器用 2 倍分辨率的临时表面把轮廓混合到填色结果上。纯色填充在 32 位目标保留各通道的高字节，在 64 位目标保留完整的 16 位值。

仅填色的折线会自动闭合并忽略笔宽。同时启用填充和轮廓时，要显式闭合才能得到内部区域。有效的开放路径仍能画出轮廓。[光栅填充构造器](../../../src/vector/geometry/vector_path_fill_builder.cpp)接受一个简单闭环。遇到相交、重叠或无法判定的接触时，填充和轮廓都不会写入。选区边界与填充范围不相交时，折线只跳过填充，组合图形则跳过两个步骤。

[矢量目标](vector-paths.zh.md)的 Vert-Line 或纯线子平面保存可编辑的线条几何。Paint 子平面可以用区域和着色面保存图形与折线的填充及轮廓。选中的线使用 `FrozenVectorLineSelection`，选中的 Paint 区域使用 `FrozenVectorToolSelection`。矢量编辑可以改变已存几何，同时让 `changed_pixels` 保持为零。

## 会话寿命与撤销

会话结束前要保持 `Document` 有效。[LineCurveToolSession](../../../include/retas/line_curve_tool.hpp)记录目标、选区、材质和单位。先调用 `begin_raw`，按需调用 `update_endpoint_raw`，再调用 `release_endpoint_raw`。直线到此完成。二次曲线还可用 `update_control_raw` 预览，最后调用 `commit_control_raw`。

使用 `PolylineToolSession` 时，依次调用 `append_raw_point` 传入顶点，最后调用 `finish`。连续重复点只保留一个。`escape` 撤回一点，剩余不超过一点时取消。核心函数 `finish_near_start` 在已存两个点后即可闭合，要求探测点与末点不同，且距离起点不超过 128 个原始单位。STAR 的闭合手势按屏幕上的点按容差判断。

`apply_line_curve`、`apply_polyline` 和 `apply_shape` 直接编辑 `DocumentData`。会话会重新检查目标，最多记录一步撤销。取消或输入过期时会丢弃草稿。光栅上，透明色可能释放整块空图块，即使可见像素没有变化。判断结果时应同时检查存储、历史和像素计数。

## 试画闭合轮廓并填色

从仓库根目录运行以下命令，以[空白 CEL](../../../tests/fixtures/blank_001.cel)为输入，把每步结果放在临时目录里。第一条线从像素 `(8, 8)` 连到 `(40, 8)`。曲线与它共用端点。第三条命令在下方加一个红色三角形。

```sh
p=build/core/paintman_process
out=$(mktemp -d)
"$p" tests/fixtures/blank_001.cel "$out/line.cel" line \
  --start-raw 128 128 --end-raw 640 128 --pen-px 5 --color64 ffff000000000000
"$p" "$out/line.cel" "$out/curve.cel" curve \
  --start-raw 128 128 --control-raw 384 640 --end-raw 640 128 --pen-px 3
"$p" "$out/curve.cel" "$out/triangle.cel" polyline \
  --point-raw 128 800 --point-raw 640 800 --point-raw 384 1280 \
  --create-line 1 --close-shape 1 --create-fill 1 --fill-color64 ffff00000000ffff
```

[直线测试](../../../tests/line_curve_tool_contracts.cpp)覆盖精细线平面和选区裁剪。[折线测试](../../../tests/polyline_tool_contracts.cpp)和[填充几何测试](../../../tests/vector_path_fill_builder_contracts.cpp)覆盖闭合、裁剪及不接受的轮廓。[STAR 处理测试](../../../tests/studio/processing.cpp)覆盖实际绘图路径。

## 取色、修线与移动

[吸管](../../../src/studio/app/view_tools.cpp)从指定来源采样一个点或一片区域。读取平面原始颜色时，[sample_spuit_planes](../../../include/retas/spuit.hpp)接收文档坐标和当前平面或最上方平面作为来源。即使采样值为白色或透明，矢量面也可能已经命中。取色不会改动画稿。

修线工具可以连接端点、平滑线条、调整线宽或推移笔画。[范围输入代码](../../../src/studio/app/drawing_tools.cpp)把扫过的轨迹转换成目标网格上的覆盖范围。核心还提供光栅[改色](../../../src/tools/line_color.cpp)、[改宽](../../../src/tools/line_volume.cpp)和[接线](../../../src/tools/joint_line.cpp)。各操作按不同方式处理平面 DPI。改宽会缩放半径和处理区域，高分辨率接线会先追踪轮廓，再画连接线。

需要柔化边缘时，[模糊工具](../../../src/filters/filter_tools.cpp)会读取相邻像素，包括输出遮罩以外的像素。范围工具处理当前平面和已标记的可见平面，在 32 位和 64 位目标上写入颜色。用[除尘](filter-dust.zh.md)清除已标记平面上的孤立墨点或填补小孔。

用抓手、缩放或旋转改变视图，用移动工具移动画稿。[画布](../../../src/studio/app/canvas.cpp)按当前视图转换输入坐标。独立的 [NativeViewport](../../../include/retas/viewport.hpp) 用定点数表示旋转和翻转，其中 4096 表示 1。[move_layer_targets](../../../include/retas/layer_move.hpp)一起准备符合条件的选中图层，移动当前根图层时还会带上文档的两个临时层。它们不会写入 CEL 画稿。相关用例见[取色](../../../tests/spuit_contracts.cpp)、[移动](../../../tests/layer_move_contracts.cpp)和[视图](../../../tests/viewport_contracts.cpp)测试。
