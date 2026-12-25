# 读取 SXF 律表并导出 CSV 或 TSF

[English](../../reference/exposure-sheets.md) · [文档索引](../README.zh.md)

要保留原画和动画两组列、台词、批注及声音引用，请使用 SXF。STAR 可以将[当前时间轴导出](../../../src/studio/app/interchange.cpp)为 SXF 或当前组的 CSV。要给 CoreRETAS 交付配套画稿和律表，请在 [STAR 完稿导出](../../../src/studio/app/finish_export.cpp)中启用 Core 律表。单独转换文件可使用下面的命令。

## 编辑单元格并检查结果

使用[镜头目录示例](cut-folders.zh.md)中 24 帧、两层的镜头。轨道和帧参数从零开始。命令行的 `--label`、图层名和演出文字只接受 ASCII。C++ 的 `set_exposure` 接受最多八个编码后的字节，不能包含 NUL。以下命令在动画第一列的第一帧写入 `12ab`，保留后续单元格。

```sh
paintman_process CUT/CUT.sxf marked.sxf score-exposure \
  --bank derived --layer 0 --frame 0 --count 1 --label 12ab
paintman_process marked.sxf rows.csv score-csv
paintman_process marked.sxf scene.tsf score-tsf
```

CSV 在第 1 帧写出原始标签。TSF 将此曝光延长至末帧，把 `12AB` 打包成 `0x000c4241`。命令行报告 24 帧、3 个页面、3 个素材项和 4 个附加项。这两种转换都不复制画稿。编号如何找到图片，见[播放与输出](playback-and-output.zh.md)。

## SXF 分段与记录长度

[ScoreData](../../../include/retas/score.hpp) 持有解码后的律表。[decode_score 和 encode_score](../../../src/io/score/score.cpp) 使用大端数值。文件头为 `WBSC`、`u16 0x0100`、`u16 7`。每段依次为 `u16` 标识、`u32` 载荷长度和载荷。七个标识须各出现一次，FF01 排在首位。编解码器保留分段顺序、扩展和文件尾。`str16` 表示 `u16` 字节数及相应的原始字节。

| 标识 | 按顺序存储的数据 |
| --- | --- |
| FF01 | 基本设置、尺寸和光标，详见下文 |
| FF02 | `str16` 指示文本、可选 `i32` 模式，扩展只能跟在模式之后 |
| FF03 | 原画各列，每层有独立长度前缀 |
| FF04 | 动画各列，每层有独立长度前缀 |
| FF05 | `u32 voice_stride` 和逐帧台词记录，每条至少六字节 |
| FF06 | `str16` 外部声音引用 |
| FF07 | 动作批注对象及铅笔标记 |

```text
FF01
  u16 visibility_count, i32 frame_count, i32 layer_count, u16 fps
  byte scene[8], byte cut[8], i32 current_frame, i32 current_layer
  u16 frame_display, u16 guide_line, u16 page, u16 settings_count
  u16 settings[settings_count], i32 visibility[visibility_count], suffix

FF03 or FF04 layer
  u32 payload_bytes
    str16 name, i32 field, u32 cell_stride
    frame_count × (u16 marker, byte label[8], byte extension[cell_stride - 10])
    suffix
```

有效律表含 4–6000 帧，每组 1–100 层，帧率为正，光标位于有效范围。场次和镜头号各含一个大端有符号 32 位数和四个后缀字节。单元格的标签固定占八字节，步长至少为十。读取器按剩余字节数检查记录数量，编码器在序列化前检查段长度。层名和指示文本保留原生编码字节。

[FF07](../../../src/io/score/score_objects.cpp) 以 `i32` 对象数量开头。每个 `u16` 标签之后是带长度前缀的公共记录，固定部分为 40 字节。标签与 `0xcfff` 按位与得到箭头 1、文字 2、淡入 4、淡出 8 或叠化 16。箭头另有固定部分为十字节的段。文字另有含 16 个固定字节和一个 `str16` 的段。投影为可编辑对象时，内外标签必须一致，文字内不能嵌入 NUL。编辑曝光会保留完整的原始对象载荷。

随后是 `i32` 铅笔笔画数。每笔的点段依次包含 `i32 count, i32 width, u32 color, u16 coordinate_width` 和 x/y 坐标对，之后是独立的 `u16 mode` 段。宽度 2 使用无符号 16 位坐标，宽度 4 使用有符号 32 位坐标。`PreserveWire` 保留宽度并要求精确表示。`NativeCanonical` 在全部有符号数值均不大于 65535 时选用宽度 2 并只保留低位，因此负坐标重载后可能变化。

## 解释曝光并保存编辑

[STAR 曝光适配器](../../../src/studio/project/exposure.cpp)将低四位解释为单一标记，原始编解码器会保留其他组合。不同使用方对这些字节的判定规则各有区别。

| 标记 | STAR 含义 | 动检和 TSF |
| --- | --- | --- |
| 0 | 延长 | 继续上一张曝光 |
| 1 | 画稿 | 用首个 NUL 前的标签替换当前曝光 |
| 2、4 | 中割、反向中割 | 保持当前曝光 |
| 8 | 空白 | 结束当前曝光 |

动检和 TSF 先检查位 1，再检查位 8。因此标记 9 在这两处选择画稿，在 STAR 的单一标记转换中会报错，在 SWF 时间轴中则会延长。[ScoreDocument](../../../src/workflow/score.cpp) 的 `set_exposure` 会将范围内**每格**都设为标记 1。标签最多容纳八个非 NUL 编码字节。`clear_exposure` 将标记设为 0，保留标签字节。要中断延长请使用标记 8。`replace_exposures` 在一个历史步骤内修改矩形区域并保留目标格原有扩展。

新建律表要求六个设置值和七个可见性槽。创建时前五项设为 `1,4,8,2,16`，保留第六项，两个光标归零，可见性初始化为 `1,1,1,0,1,1,1`。启用背景时占用第一对列。`score-cut-create` 使用 24 FPS、帧显示 8、参考线 6 和页长 144。场次和镜头号取 `text_1c` 和 `text_28`，有效值为 1–9999，可带至多三个字母，导入时转大写。无效文本得到零，整数溢出时报错。

插入、重命名和删除图层时成对处理。增删帧同时覆盖两组和台词。`--index -1` 表示从末尾追加或删除。实际数量按可用范围和 4–6,000 帧的总长限制截短。即使使用 `--adjust-motion 0`，缩短律表时也会删除两个锚点都超过新末帧的 FF07 动作。只有一个锚点越界时，会将它移到新末帧。

`score-copy` 根据原画中的正编号锚点及相对步进为启用的动画列生成编号。重复锚点复用原映射。向下步进会低于 1 时，可以整体提高之前的编号以保持正数。接受操作后即使结果相同，也会记录一步单元格历史。取消时不应用。移动光标不增加历史。锁定、撤销附加状态和交换格式模板不写入 SXF。

[ScoreWorkflow](../../../src/workflow/score_workflow.cpp) 先打开 SXF，再尝试关联父目录中类型 1 或 2 的镜头。普通关联错误会保留可用的律表，原因见 `association_error()`。同路径 `save` 保留子目录缓存。路径变化或显式 `save_as` 会在写入后刷新关联。`save_interchange` 写入 CSV 或 TSF，将文档标记为已保存，保留历史及 SXF 路径，再刷新原关联。显式 `close()` 释放根对象并写入待保存的索引。打开或刷新可能写入[镜头元数据和缩略图](cut-metadata.zh.md)。

## 选择 CSV 内容

STAR 导出选中的一组，采用带 BOM 的 UTF-8，首列为 `Frame`，帧号从 1 开始，延长格展开为当前画稿。空白会结束延长。中割和反向中割显示为 ○ 和 ●。[兼容 CSV 编码器](../../../src/io/score/score_csv.cpp)则在台词列两侧写出完整的两组，使用 CRLF，无 BOM，逐帧取存储字节，包括标记 0 下仍保留的标签。可见性和层字段不参与过滤。

兼容格式只有一层时，首行以逗号结尾。多层时补带引号的空格。第二行列出层名，帧号和台词列留空。原画标记为 2、台词为 `Hi"!`、动画标签为 `7` 时，解码后的示例如下。

```text
"Frame","原画","台词","动画",
"","A","","A"
"1","○","Hi""!","7"
```

默认表头字节依次为 `D4 AD BB AD`、`CC A8 B4 CA`、`B6 AF BB AD`。原画按 2、4、8 的次序检查标记位，分别写 `A1 F0`、`A1 F1` 和 `A1 C1`。动画只检查位 8。其他情况写原始标签。名称、标签和台词前六个字节均遇 NUL 截止。只有台词会把内嵌引号写两次。`score-csv` 遇到有效层名内的 CR 会报错。以 CSV 为目标的 `score-context` 会对层名应用[识别 CP936 的字符串展开](../../../src/io/score/score_native_text.hpp)，保留双字节字符并将 CR 展开为 CRLF。

## 读取 TSF 5600

[TsfData](../../../include/retas/tsf.hpp) 表示大端字节流，从偏移零的 `15 e0`（5600）开始，后接四个 `u32` 前导字。`CRTS` 和 `CRDT` 属于外部元数据。后续各段由 `u32` 指定载荷长度，类型由所在顺序决定。[decode_tsf 和 encode_tsf](../../../src/io/score/tsf.cpp) 保留前导字、binary64 位模式、标志、未知字段、段尾和文件尾，分配前检查数量、剩余字节和解码存储量。

表中 `F` 为源记录数，`s` 为 `str16`，`u32[n]` 表示连续 n 个数值。Main 中十个头部字符串各限 63 字节，注释限 65535 字节，其他字符串限 255 字节。

| 段顺序 | 段尾扩展之前的载荷 |
| --- | --- |
| Main | `u32[4]` 依次为源、页面、附加项、素材项数量，`u32[3]` 为宽、高和 DPI，随后为 `u16 flag0, u32 fps, u16 flag1, u32 step, u32 guide, s[10], s comment` 和 94 字节 |
| Control | `u32[2], u16[3], u32[4]` |
| Source folder | `s folder, s filename, u32(72), byte[72], u32 tail` |
| Global source | `s name, u32[2], u16, u32[3]`，F 条 108 字节记录 |
| 每个页面 | `s name, u32[7], u16[3], u32[7]`，F 个 121 字节单元格，F 对 `u32 mode1, u32 mode3`，`u32 tail` |
| 每个素材项 | `s name, s path, u32(72), byte[72], u32 child_count, u32[2]`，各子项，`u32[3]` |
| 每个附加项 | `s name, u32 color`，F 条 99 字节变换 |

变换含三组 `u64[3], byte[3]`，随后是 `u64[2], byte[2]` 锚点。全局记录再加一个 `u64` 和一个标志。页面单元格含 `u32 exposure`、变换和两个各带一个后随标志的 `u64` 值。全部单元格之后才存放逐帧模式对。子项为 `s name, u32[2], u64, u32[2]`。

### 从律表生成 TSF

独立写入器对 `L` 层、`F` 帧生成 `L+1` 个页面和同样数量的素材项、`L+2` 个附加项，前导字为 `0, 0, min(L+2,4), min(F,24)`。页面和素材项的第零项都是 `-BG`。其余页面使用动画列名，素材项则从 `A` 排到 `CV`。附加项为 `CAM`、`-BG`、`#01` 等。非摄像机项循环使用颜色 `ffcc33, 00ff00, ff0000, 99ff99, 00ffff, ff00ff, 3399ff, cc99ff`。

独立画布为 720 × 540、72 DPI。Main 标志为 1 和 3，步长 144。控制值为 `(0,0) (4,3,1) (0,1,1,0xffffff)`。变换标志为 1，中间三项均为 100.0。CAM 附加项首组为 `(360,270,500)`，锚点为 `(360,270)`。源目录和文件名留空。帧率、参考线、场次、镜头号、指示和动画延长格取自 SXF。原画、台词、声音、可见性和 FF07 不参与转换。

取延长后标签的最后一段数字，上限为 6000。没有数字或数字为零时得到零。没有后缀时直接使用数字。后面至多两个字母、`+` 或 `-` 在转大写后按 `(number << 16) | (second << 8) | first` 打包。`score-tsf` 调用 `make_tsf_score_scaffold`，使用不含 NUL 和 CR 的 ASCII 文本。以 TSF 为目标的 `score-context` 调用 `make_tsf_score`，展开 CP936 字符串并跳过双字节后缀字符。两者都要求场次和镜头号的四字节后缀内有 NUL，指示文本不超过 32767 字节。

新建 SWF 包时，`make_tsf_swf_sidecar` 接收输出画框、整数 DPI、标题和话数。CAM 使用截断后的半宽和半高。排除精确匹配的 `-LO` 和 `-BG` 后，`G` 个符合条件的空组得到 `max(L+1,G+1)` 个素材项。每个空组都覆盖下标 1 而不推进，最后一个组名生效。STAR 完稿导出图像时另行映射素材。它按工程实际合成顺序排列动画页面，将素材项与页面对齐，填入图片名、尺寸和 DPI，并在律表列之后追加未曝光的目录。未交付的画稿在该投影中留空。

参见 [SXF 样例](../../../tests/score_codec_contracts.cpp)、[编辑与撤销](../../../tests/score_document_contracts.cpp)、[批注对象](../../../tests/score_objects_contracts.cpp)、[CSV 字节](../../../tests/score_csv_contracts.cpp)、[TSF 记录](../../../tests/tsf_contracts.cpp)和 [STAR 完稿测试](../../../tests/studio/finish.cpp)。
