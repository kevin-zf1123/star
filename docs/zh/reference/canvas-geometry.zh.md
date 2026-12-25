# 修改画布、裁切画稿和调整分辨率

[English](../../reference/canvas-geometry.md) · [文档索引](../README.zh.md)

先决定如何处理新边界外的画稿。STAR 可以把这部分内容留在可编辑图层上，扩边后还能看到原来的线条。下面的 CEL/DGA 命令则按指定矩形生成新页面。

| 目的 | 入口 | 结果 |
| --- | --- | --- |
| 画稿留边、调整取景 | **编辑 > 修改画布大小** 或 **修改所有胶片画布大小** | 保持比例和 DPI。扩边后可以重新显示画稿。 |
| 以基准点裁切或补边 | `image-size` | 平移页面原点，把采样值复制到目标范围。 |
| 裁到选区范围 | `trim` | 在选区坐标中计算给定矩形与页面的交集。 |
| 指定像素数和分辨率 | `image-resolution` | 按指定像素宽高重新生成各平面。 |
| 让纸张适应摄影框 | [画框和纸张命令](frames-and-guides.zh.md) | 按文件中的画框角点、四侧余白和对齐方式调整。 |
| 镜像或旋转整页 | `mirror-horizontal`、`mirror-vertical`、`rotate-left`、`rotate-right` | 一起变换支持的全部图层。旋转 90 度时宽高互换。 |

## 调整正在作画的镜头

在 STAR 中拖动画布边界，按住空格可平移，按 Enter 应用。同一个 CLIP 的胶片共用画布。**修改所有胶片画布大小** 会跳过固定参考图和只读画稿。即使原来的尺寸不同，各张也会按九宫格中选定的基准点对齐。参见[新建、打开与保存](../studio.zh.md)。

[CanvasChange](../../../src/studio/project/canvas_size.cpp) 为每张参与调整的胶片记录画稿标识和版本、所属文档、撤销位置、选区版本和边界。后台逐张准备替换文档，编辑线程中的 `exchange` 在交换前先检查整批对象。中途若有画稿被改动，本次操作失效。调整前请先结束浮动选区、变形、画框移动和文字编辑。

图层存储范围覆盖新页面与原有图层的并集。矢量坐标按 1/16 像素平移，光栅笔刷的采样点、笔迹范围、网格和辅助线跟着页面原点移动。蒙版按各自的坐标空间调整。[编辑器](../../../src/studio/app/canvas_size.cpp) 将整批调整作为一次画布尺寸操作，按对应的撤销类别设置记录。撤销和重做都能用准备好的文档再次交换。

## 试用 CEL 命令

按[命令行指南](../command-line.zh.md)构建后，从仓库根目录运行。样例尺寸为 2340 × 1654，分辨率为 144 dpi。下列命令把结果写到临时目录，保留原文件。

```sh
process=build/core/paintman_process
src=tests/fixtures/blank_001.cel
out=$(mktemp -d)
"$process" "$src" "$out/center.cel" image-size --image-width 160 0 144 --image-height 96 0 144 --image-placement 9
"$process" "$src" "$out/crop.cel" trim --trim-rect 20 10 100 60
"$process" "$src" "$out/resampled.cel" image-resolution --resolution-pixels 120 90 --resolution-dpi 200 --image-width 120 0 200 --image-height 90 0 200
"$process" "$src" "$out/turned.cel" rotate-left
```

第一条命令返回 `target_x=1090` 和 `target_y=779`。第二条从 (20, 10) 开始，保留 100 × 60 像素。后两条分别输出 200 dpi 的 120 × 90 页面和 1654 × 2340 页面。每条命令都输出 JSON。即使没有改动画稿，命令也可能按指示写出文件。

### 基准点和裁切坐标

[ImageSizeRequest](../../../include/retas/document_geometry.hpp) 与 `--image-placement` 共用一套编号。从左上角开始顺时针排列，中心为 9。

| 左 | 中 | 右 |
| --- | --- | --- |
| 1 | 2 | 3 |
| 8 | 9 | 4 |
| 7 | 6 | 5 |

在每个方向上，用原尺寸减去新尺寸。靠起点的一侧取 0，居中取差值的一半并向零取整，靠终点的一侧取整个差值。编号 10 使用 `--image-custom x y` 的相反数。居中扩宽 3 像素时，画稿左侧加 1 像素，右侧加 2 像素。Image Size 的宽高分别允许 64 至 20,000 像素。

`--trim-rect x y width height` 使用选区蒙版的坐标。给定 `--trim-origin ox oy` 后，页面在这个坐标系中的起点是 (−ox, −oy)。`trim_packet` 读取选区边界和原点，`can_trim_document` 检查状态是否非零。裁切时直接用给定的矩形。交集为空或目标尺寸与原页面相同，页面保持原样。

### 分辨率和物理长度

`--image-width` 和 `--image-height` 各接收数值、单位和参考 DPI。单位 0 表示参考 DPI 下的像素数。其他可用单位包括厘米 (1)、毫米 (2)、英寸 (3)、磅 (5) 和 1/4 毫米 (6)。例如，长度 `100 0 144` 在 288 dpi 下占 200 像素。

执行 `image-resolution` 时，`--resolution-pixels` 独立指定输出像素宽高。`--resample 0` 保持文档原 DPI，但如果像素尺寸变化，仍会重新生成图像。默认的 `--resample 1` 还会应用指定的 DPI。

| [BaseInfo](../../../include/retas/document.hpp) 字段 | 调整分辨率后的值 |
| --- | --- |
| `lengths[0..1]` | 按生效 DPI 记录的像素宽、高 |
| `lengths[2..5]` | 画框模式 0 下，依次为取整的页面中心和页面尺寸。其他模式下，画框图层可以移动原点。 |
| `lengths[6..9]`、`lengths[12..13]` | 原有的四侧余白和内缩量 |
| `lengths[14..15]`、`dialog_dpi` | 请求的长度和 DPI，即使文档 DPI 保持原样也会记录 |

复制长度时始终写入数值。单位为 −2 时保留目标单位。参考分辨率大于 0 时才替换旧值。各光栅平面、矢量点和线宽怎样变化，见[重采样规则](resampling.zh.md)。

## 提交和撤销

[文档几何处理](../../../src/document/document_geometry.cpp)先准备文档和选区的副本，按需提交浮动内容，逐层检查数据，包括隐藏和锁定的图层。写回前再检查原始数据、选区和正在进行的编辑。图层无效、操作取消或原文档已变化时，保留当前画稿。

Image Size、Trim 和 Fit 改变尺寸后会清空选区、撤销和重做记录。接受 Resolution 时，即使只更新元数据，也会清空这些记录。需要分别检查 `metadata_changed` 和 `geometry_changed`。Image Size 在尺寸相同时仍可能提交浮动选区。传入 `--geometry-confirm 0` 可放弃修改。需要回退时请保留输入文件。

整页镜像和旋转可以通过逆变换撤销。[整页变换示例](../../../tests/page_geometry_contracts.cpp)按表格中的四个命令顺序使用编号 28 至 31。对应原生命令名为 `CEL_MIRRER_HORZ`、`CEL_MIRRER_VERT`、`CEL_ROTATE_LEFT` 和 `CEL_ROTATE_RIGHT`。只想移动选中的部分时，使用[浮动选区](floating-selection.zh.md)。

[几何测试](../../../tests/document_geometry_contracts.cpp)覆盖对齐、裁切和写回。[分辨率测试](../../../tests/document_resolution_contracts.cpp)区分像素内容变更和单独更新元数据的情况。
