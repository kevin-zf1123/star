# 导出单张画稿

[English](../../reference/image-output.md) · [文档索引](../README.zh.md)

导出已打开画稿的静态图像，请用 STAR 的导出菜单。处理独立 CEL 或 DGA 时，可按希望保留的内容选择命令。时间轴和整镜头输出见[播放与输出](playback-and-output.zh.md)，纸面布局见[打印](printing.zh.md)。

| 目标 | `paintman_process` 操作 | 文件内容 |
| --- | --- | --- |
| PNG | `render` | 按文档尺寸合成的单张图像 |
| CEL 或 DGA | `raster-export` | 新文档，含 32 位光栅图层，可选画框和余白 |
| EPS | `eps-export` | 首个符合条件的矢量图层中的路径和实色填充 |
| SWF | `swf-export` | 白底单帧，含矢量描边、实色和渐变 |

## 在 STAR 中导出静态图像

1. 先结束浮动编辑、文字预览、画框或消失点移动。激活画稿并打开[导出菜单](../../../src/studio/app/export_menu.cpp)。选择 JPEG、PNG、TIFF、TGA 或静态图像对话框。对话框还提供 BMP、WebP、SGI 和 PIC。直接选择 TGA 时默认启用二值化。
2. 选择画布、选区、非透明内容、当前图层或纸张画框。选区须处于活动状态，所选画框须存在于动画纸上。按内容裁切要求至少有一个非透明像素。只导出当前图层时，将其从分组和剪贴关系中单独取出。
3. 在[图像对话框](../../../src/studio/app/image_dialog.cpp)中设置裁切量、尺寸和颜色。只填一个像素尺寸时，STAR 按裁切后的宽高比计算另一边。JPEG、PIC 和关闭透明通道的输出使用白底。请选择新文件名，使用匹配的扩展名或省略扩展名。

[静态图像处理](../../../src/studio/app/image_export.cpp)在打开对话框时取得画稿、选区、纸张和工作色彩配置。程序先裁切再缩放，先转换色彩配置再处理灰度或黑白，最后新建文件。初始渲染区域和最终图像各自最多 134,217,728 像素，输出每边最多 65,535 像素。参见 [STAR 导出测试](../../../tests/studio/workbench.cpp)。

## 渲染 PNG 或生成光栅文档

在仓库根目录运行。第一条导出命令直接渲染源文件。接下来的两条先生成保留余白的 DGA，再把它渲染为每通道 16 位的 PNG。

```sh
out=$(mktemp -d)
src=tests/fixtures/brush_b_guard_repair.cel
build/core/paintman_process "$src" "$out/page.png" render --png-filter paeth
build/core/paintman_process "$src" "$out/layers.dga" raster-export --export-whole 1 --export-include draft 0
build/core/paintman_process "$out/layers.dga" "$out/rgba16.png" render --png16
```

[`render`](../../../src/cli/process.cpp) 可用 `--depth 32` 或 `--depth 64` 指定合成位深。`--png16` 强制使用 64 位合成，并写出每通道 16 位的 PNG。省略时 PNG 为每通道 8 位。JSON 的 `depth` 表示合成位深。可选滤波器有 `none`、`sub`、`up`、`average` 和 `paeth`。画稿需要已安装的字体时，两种操作都接受 `--text-font-backend system`。

[`prepare_raster_export`](../../../include/retas/raster_export.hpp) 同步读取源文档，返回独立的 `DocumentData`，保留原画稿、缓存、选区和历史。调用返回前请保持源数据稳定。命令行要求使用独立的 `.cel` 或 `.dga` 目标，完整编码后才替换目标文件。参见[光栅命令行测试](../../../tests/raster_export_cli_contracts.cpp)。

### 控制取景和尺寸

[页面计算](../../../src/canvas/raster_export.cpp)默认去掉四边余白。程序按源 DPI 分别换算各边，从原点坐标减去左、上余白，并将画稿同步平移。`--export-whole 1` 保留整张画布。宽、高或 DPI 设为零时沿用相应的源文件默认值。

| `--export-size` | 尺寸规则 |
| --- | --- |
| `original` | 保留源 DPI 和裁切后的长度。 |
| `resolution` | 用 `--export-dpi` 改变分辨率，保留物理长度。 |
| `pixels` | 源 DPI 乘以 `--export-width` 与源画框宽度的比值。只有裁切页面才另按 `--export-height` 与源画框高度的比值缩放高度。 |

例如，将请求的画框宽度加倍会使 DPI 加倍，即使保留了余白也是如此。整页导出忽略指定高度。基准宽高取自 `BaseInfo.lengths[4]` 和 `[5]`。

### 选择图层和描线设置

可重复使用 `--export-include category 0|1`，依次调整类别。下表中的类型编号用十六进制表示。[类别测试](../../../tests/raster_export_contracts.cpp)也覆盖隐藏平面和调整图层的作用范围。

| 类别 | 图层类型 | 默认 |
| --- | --- | --- |
| `draw` | `12000200`、`22100000` | 开 |
| `paint` | `11000800`、`11001000`、`21200000` | 开 |
| `raster`、`draft` | 依次为 `10000100`、`10000400` | 开、关 |
| `modify` | `14002000`、`24400000` | 关 |
| `indicate` | `18004000` | 开 |
| `shadow` | `10010000`、`10040000` | 开 |
| `select`、`mask` | 依次为 `10008000`、`20000100` | 关、开 |
| `text`、`frame`、`shape` | 依次为 `40000800`、`40001000`、`40002000` | 开 |
| `ruler`、`grid`、`guide`、`vanishing` | 依次为 `40004000`、`40008000`、`40010000`、`40020000` | 关 |

`48040800` 要求同时启用 `text` 和 `indicate`。调整图层（`40000200`）始终通过类别检查。渲染器在筛选前绑定查找表，所以即使排除一个图层，它也会消耗只针对下一层的调整。隐藏图层仅在 `family & 0x03000000` 非零时通过可见性检查。隐藏平面的例外是 `11110002`、`11110001` 和 `12100001`。

导出器按保存顺序处理各层。生产画稿保留成对的上色与主线平面，画框层直接复制，其余纳入的类型生成普通光栅层。`--export-change-main-line-color 1` 配合 `--export-main-line-color64` 只改变最后一个主平面中非透明像素的 RGB，保留透明度。空文档的当前层为 -1。

默认描线类型为 1，数值为 100。`--export-trace-type 0` 对四倍矢量采样求加权均值，其他类型取出现最频繁的样本。一位线稿按完整的 8 × 8 单元计算覆盖量，公式为 `floor(255 * setBits / 64)`，32 和 33 个置位分别得到 127 和 131。类型非零时，按 `--export-trace-value` 计算阈值 `255 - uint8_t(trace_value)`。

需要保留文字时请选用系统字体后端。导出器按源 DPI 分别生成字形和指示线掩码，依次绘制到与裁切后源页面同大的临时图像中，再复制结果。后一个文字平面的透明像素可能覆盖前一个平面。若在准备阶段前排除文字，则无需字体。参见[文字导出测试](../../../tests/text_raster_export_contracts.cpp)。

## 判断 PNG 与内嵌预览不同的原因

[`render_retas_image_base`](../../../include/retas/retas_resources.hpp) 在临时副本中显示生产色层 `11000800` 和 `11001000` 及其平面，并把图层不透明度设为 100%。[标准图像](../../../src/io/cel/retas_resources.cpp)中，原本可见的 `11001000` 会抑制可选白底。效果允许时渲染器优先尝试原生整栈渲染。遇到支持范围外的图层时可以改用文档整体合成。内容无法渲染、数据损坏或资源耗尽时可能中止输出。

| 原生请求 | 排除的图层 | 线稿与上色采样 | 默认背景 |
| --- | --- | --- | --- |
| 标准图像 `0x322` | 选区 `10008000` 和阴影指定 `10040000` | 四倍加权 | 透明 |
| 普通预览 `0x61` | 选区 | 一倍 | 白色 |
| 高质量预览 `0x361` | 选区 | 四倍加权 | 白色 |

[原生渲染器](../../../src/vector/render/vector_line_output.cpp)按保存顺序逆向绘制可见图层。逆序扫描中首个类型含 `0x04000000` 位的可见图层提供背景 RGB。没有背景时，若只有一个可见绘图层且恰好存有一个平面，可以直接复制。第二个平面即使隐藏也可能关闭直接复制。颜色为 `(17,34,51)`、不透明度为 50% 的一位掩码直接输出 `(137,145,154,127)`，归一化后则为 `(18,34,52,127)`。

### 检查光栅位深与 DPI

普通光栅图层按平面选择处理方式。被跳过的平面不写像素，仍计入直接复制条件。切换到 64 位输出前可核对下表。

| 源平面 | 32 位目标 | 64 位目标 |
| --- | --- | --- |
| 与页面同 DPI 的 1 或 8 位 | 使用固定 RGB 或黑色的覆盖掩码 | 跳过 |
| 与页面同 DPI 的 2 或 16 位 | 跳过 | 跳过 |
| 与页面同 DPI 的 24 位 | 紧排 BGR，取物理存储中的下一字节作覆盖量 | 跳过 |
| 与页面同 DPI 的 32 或 64 位 | RGBA | RGBA |
| 恰为页面 DPI 的 2、4 或 8 倍的 1 位 | 统计对应单元的置位数 | 仅八倍，使用黑色 |
| 其他 DPI 和位深组合 | 跳过 | 跳过 |

24 位 BGR 所需的额外字节可能来自填充区或下一行。若部分覆盖的目标需要读取源图块以外的字节，渲染就会失败。八倍一位源写入 64 位目标时，部分覆盖值仍在 0–255 范围内，写入位置每次前进两个物理行。越过所属图块时会报错。

[通道转换和混合](../../../src/vector/render/vector_line_output.hpp)按图层不透明度计算浓度 `D = floor((M * percent + 49) / 100)`，其中 `M` 为 255 或 65535。50% 时分别得到 127 和 32767。普通图层的固定色平面写入 64 位目标时，会将保存的透明度与浓度按位或。下表的源透明度 `A` 使用原始精度。

| 源到目标 | 应用浓度后的透明度 |
| --- | --- |
| 32 -> 32 | `A * (D + 1) >> 8` |
| 64 -> 32 | `A * (257 * D + 1) >> 24` |
| 32 -> 64 | `A * (D + 1) >> 8` |
| 64 -> 64 | `A * (D + 1) >> 16` |
| 32 -> 64，白色抠像 | `257 * A * (D + 1) >> 16` |

没有调整表时，模式 5 在 RGB 转换后把纯白变为透明。近白的 64 位样本在 32 位目标上可能因此消失。有调整表时，合成先判断原始白色再映射，直接复制跳过抠像。普通图层的模式 2 在页面 DPI 下使用完整浓度，缺失块按白色填充。其不透明 RGBA 操作即使写入 64 位目标也把透明度写成数值 255。参见[像素测试](../../../tests/vector_line_output_contracts.cpp)和[上色测试](../../../tests/vector_paint_image_contracts.cpp)。

## 写出 EPS 或单帧 SWF

```sh
out=$(mktemp -d)
src=tests/fixtures/vector_brush_interval/i1-circle.d32-paint-paint1.cel
build/core/paintman_process "$src" "$out/drawing.eps" eps-export
build/core/paintman_process "$src" "$out/drawing.swf" swf-export
```

[EPS](../../../include/retas/eps_export.hpp) 和 [SWF](../../../include/retas/swf_export.hpp) 查询按保存顺序选择首个可见的线稿层 `0x22100000` 或上色层 `0x21200000`。当前图层、标记与选区不影响选择。两种查询均不检查几何。即使该层没有可绘制内容，编码器也不会改选下一层。

| 输入 | EPS | SWF |
| --- | --- | --- |
| 无匹配图层 | 不写文件 | 不写文件 |
| 匹配图层的边界为空 | 不写文件 | 舞台有效时写白底单帧 |
| 保存的边界有面积，路径为空 | 页面可能含空描边或空填充 | 可能消耗字符编号但不放置形状 |

请检查 JSON 的 `generated` 和 `bytes`。成功返回 `generated=false` 时，已有文件保持原样。库调用方拿到空 `Bytes` 时也应跳过写入。命令行不接受附加选项，检查后缀时忽略大小写，并拒绝与输入相同的文件，包括硬链接。引用无效、变宽线缺少宽度节点、DPI 无效或取消都会在写出前中止编码。参见 [EPS 命令行测试](../../../tests/eps_export_cli_contracts.cpp)和 [SWF 命令行测试](../../../tests/swf_export_cli_contracts.cpp)。

### 核对矢量几何与颜色

两种格式均遍历可见的线稿平面 `21110001`、`21120001`、`21210001`、`21220001` 和上色平面 `22100001`、`22100002`。选择值非零时正向遍历模型，为零时反向。每条线只在起点移动一次。首个模型的固定宽度位启用时采用已保存的半宽，否则将半宽乘以所有缩放样本之和，再除以样本数。随后加倍并换算为输出单位。

[EPS](../../../src/io/eps_export.cpp) 按已保存的线条和面外轮廓边界计算页面。孔洞不会扩大页面。只有左、上坐标为负时才平移到零。点数比例为 `72 / (16 * layerDPI)`。二次曲线的端点为 A、B，控制点为 Q 时，三次曲线控制点取 `(A + 2Q) / 3` 和 `(B + 2Q) / 3`。实现先按 32 位整数回绕求和，再乘以双精度的三分之一近似值。输出翻转 Y 轴，保留三位小数，使用 16 位 RGB，忽略透明度。只有实色面写入填充路径，孔洞方向按非零环绕规则生效。参见 [EPS 字节示例](../../../tests/eps_export_contracts.cpp)。

[SWF](../../../src/io/swf_export.cpp) 按文档 DPI 扣除纸张余白，用图层原点减去左、上余白得到画稿偏移，再将原始坐标乘以 `1440 / (16 * layerDPI)`，向零截断。舞台每边须在 1–32767 twip 之间。21 字节 FWS4 文件头指定每秒 12 帧、共一帧。写入器设置一次白色背景，再为各图形依次写入成对的 `DefineShape3` 和 `PlaceObject2`，最后写 `ShowFrame` 和 `End`。符合条件的图层即使没有图形，也会得到白底的一帧。二次曲线保持二次，仅在量化后的控制点与端点重合时降为直线。

SWF 描边不透明。实色填充保留透明度，各通道取高字节。渐变色标保留原顺序，通道值除以 257，位置取 `trunc(position * 255)` 的低字节。每个色标只能属于一个描述对象。纹理按填充样式零处理，两侧填充样式相同的边不输出。参见 [SWF 字节示例](../../../tests/swf_export_contracts.cpp)。

## 查询其他文件格式

[批处理](batch-processing.zh.md)可检查 [`default_batch_image_codecs`](../../../src/io/image/batch_image_codec.cpp) 返回的 `decode` 和 `encode` 回调。注册表可读写 CEL、DGA、BMP、DIB、TIFF、TGA、SGI、PIC、PICT 和 PCT。LIF、SKF 和 [SVD](../../../include/retas/svd.hpp) 只支持输入。RAW 和 YUV 只支持输出。始终可以写 PNG。读取 PNG 和 JPEG、写入 JPEG 都要求同时启用 [PNG 和 JPEG 后端](../../../cmake/Backends.cmake)。

重新编码光栅文件时请保留画稿及其解码上下文。`FF01` 按行存储主线掩码，高位在前。`FF06` 按颜色存储 PackBits 掩码。资源写入器可以复用未修改的阴影数据。若 `can_write_compatible()` 返回 false，请在保存前检查 `unsupported_existing_ids` 和 `has_unrendered_document_content`。参见[资源测试](../../../tests/retas_resource_contracts.cpp)。
