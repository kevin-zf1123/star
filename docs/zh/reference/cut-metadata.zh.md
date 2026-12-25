# 读写镜头元数据

[English](../../reference/cut-metadata.md) · [文档索引](../README.zh.md)

用 `mn6-info` 查看镜头的纸张、工序和模型引用，用 `cf6-info` 查看单个目录登记的画稿。这两条命令只读文件中的字节，不打开引用的图片，也不刷新目录。要创建工程、载入模型或按磁盘内容更新索引，请参见[镜头目录](cut-folders.zh.md)。

```sh
paintman_process CUT/CUT.mn6 - mn6-info
paintman_process CUT/CUT.mn6 copy.mn6 mn6-copy
paintman_process CUT/Inbetween/A/cfinfo.cf6 - cf6-info
paintman_process - sample.cf6 cf6-write --cf6-entry A012.cel 7 3
paintman_process sample.cf6 copy.cf6 cf6-copy
```

两条复制命令都会完整解码再编码。原始编解码器返回独立持有的数据，保留字节串、各层段尾和文件尾。遇到截断或不可能的数量，会在分配集合前拒绝。JSON 用十六进制表示字节字段，用 16 位十六进制数表示 binary64 位模式。`mn6-create` 使用输入 `-`、目标文件、`--mn6-kind` 和镜头示例中的九个 `--mn6-label-hex` 值。

## MN6 中的 CT06

[Mn6Archive](../../../include/retas/mn6_archive.hpp) 在磁盘上以 `CT06` 和大端 `u16` 版本号开头，接受 `0x0000` 至 `0x01ff`。[编解码器](../../../src/io/project/mn6_archive.cpp)按顺序读取四个大端段落。每段开头的 `u32` 记录载荷长度，不含前缀。字符串以 `u16` 字节数开头。每段可以在已知字段之后保留扩展字节。

| 段 | 按文件顺序排列的内容 |
| --- | --- |
| RootInfo | 标量段、AnimationPaper 段 |
| Categories | 三组集合，每组以 `i32` 数量开头，后接相应数量的 Category 段 |
| Models | `i32` 数量、`i32 selected_model`、各 Model 段 |
| PencilGroups | `i32` 数量，后接无独立长度前缀的组头及其 Stroke 段 |

标量段依次包含 `u16 kind`、四个字符串 `text_04/10/1c/28`、`i32 field_34`、`i32 field_38`、字符串 `text_48` 和 `i32 field_54`。名称中的数字标识对象字段。AnimationPaper 内含纸张名称段和 BaseInfo 段。BaseInfo 的布局如下。

```text
Length[0], Length[1], i32 frame_mode
Length[2..13], u64 scale_bits
Length[14], Length[15], u64 dpi_bits, u64 dialog_dpi_bits, i32 flags
Length = u64 value_bits, u32 unit, u64 dpi_bits
```

以整数保留 binary64 的有符号零、无穷和 NaN 载荷。`make_mn6_archive` 为每个长度设置 144 的参考 DPI。默认纸张为 720 × 540 像素。画框尺寸为 22.57 × 16.93 厘米，按默认 144 DPI 换算为 1280 × 960 像素。

| 长度下标 | 新建 CT06 的值 | 从 MNG 读入的值 |
| --- | --- | --- |
| 0–3 | 720、540、0、0（单位 0） | 相同 |
| 4–5 | 22.57、16.93（单位 1） | 标签 1 和 2（单位 0），标签 3 为正时用作参考 DPI |
| 6–9 | 2、1.5、2、1.5（单位 1） | 四个零（单位 1） |
| 10–13 | 2.2、1.65、2.2、1.65（单位 1） | 相同 |
| 14–15 | 720、540（单位 0） | 相同 |

新 CT06 使用版本 `0x0100`、画框模式 1、标志 1、缩放 100 和对话框 DPI 144。字符串 10、1c、28 均为 `1`，其他根字符串为空。字段 34、38、54 分别为 24、0、1。模型列表为空，选择值为 0，另有一个 640 × 480 的空铅笔组。加载 MNG 时类型为 2，标志为 0，主 DPI 取标签 3，字段 38 取标签 4，字段 54 为 0。

### 工序、指示与铅笔标记

- Category 依次存放 `i32 kind`、名称和负责人字符串、`i32 field_1c`、`u32 time`、`i32 child_count`。每个子段含字符串、`i32 field_0c`、第二个字符串和 `u32 time`。新建时三组类型分别为 0–2、3–5、6–8，使用传入的标签，子项为空，时间为 `0xffffffff`。`set_category_progress` 设置负责人、日期存在标志和时间。`append_category_check` 要求第一个字符串非空，`field_0c` 为 0–2。
- Model 依次存放 `i32 field_00`、`u32 time`、字符串 54/60/6c、三个 `u32` 值 78/7c/80、`i32 field_84`、图像路径和 `i32 relative_path_flag`。`set_direction` 将新指示插到首位，编辑时保留原编号和时间。
- 铅笔组的三个 `i32` 字段是宽度、高度和笔画数。每个 Stroke 段含 `i32 point_count`、`i32 width`、`u32 color`、`u16 coordinate_width` 和若干 x/y 坐标对。宽度 2 表示无符号 16 位坐标。其他值都使用有符号 32 位坐标，原始编码时保留该宽度值。

[CutFolderRoot](../../../src/io/project/cut_folder_root_load.cpp) 将已知字段载入运行时对象。版本设为 `0x0100`，丢弃扩展，替换类型 0–8 的工序名，必要时补一个空组，铅笔画布设为 640 × 480。长度总是采用新数值。单位为 `0xfffffffe` 时保留目标单位，仅正参考 DPI 会替换原值。主 DPI 单独读取。保存时若一笔的全部有符号坐标都不大于 65535，则只写低 16 位。因此内存中的 `-1` 重开后可能成为 65535。否则写宽度 4。

## CF06 索引与文字转换

[CF06](../../../include/retas/cel_folder.hpp) 与 CT06 使用相同的版本范围、字节序、段长度和字符串格式。文件标识为 `CF06`，唯一的外段依次含 `i32 field_70`、`i32 count`、`i32 field_74` 和每行各自的段。行内为文件名、编号字符串和 `i32 position`。默认空文件为 22 字节，三个值依次为 10、0、1。`cf6-write` 支持 `--cf6-field70` 和 `--cf6-field74`。只要提供 `--cf6-entry filename number position`，就会按参数顺序替换全部记录。

原生索引和根目录读取默认使用代码页 20127。编辑或刷新 CF06 时可用 `--pref-code-page` 指定。命令行记录参数使用 UTF-8，只编码一次。每个编码后的字符串上限为 65535 字节。宿主文件名必须能无损往返并构成安全的单个路径分量。模型路径和工序资源标签用 ASCII，根字段、负责人、检查记录和模型说明用 `metadata_encoding`。

归档字符串读取器遇到首个可达的 NUL 时停止。遇到 CR 时可能先移动后续字节，再把下一个字节改为 LF。`CR X` 变成 `CR LF`，`CR X Y` 变成 `CR LF X Y`。移动可能使原 NUL 之后的字节重新可见。写入时遇 NUL 停止，删除每个 CR 后紧跟的一个字节，拒绝末尾 CR。原生 CF06 保存使用版本 `0x0100`，只写已知字段。

## MNG 管理记录

每条[管理记录](../../../src/io/project/management_file.cpp)由小端 `u32 tag`、小端 `u32 length` 和指定长度的字节组成，无填充。创建时写入 `00 00 00 00 01 00 00 00 30`。原始编解码器接受空文件，保留未知标签、重复项、内嵌 NUL 和空载荷。镜头读取器要求标签 1–8 齐全，且 1–4 能转为整数。

| 标签 | 根保存时写入的值 |
| --- | --- |
| 0 | ASCII `0` |
| 1、2 | 长度 4 和 5 按主 DPI 换算成画框像素尺寸 |
| 3、4 | 主 DPI 截断成 `int32`，以及 `field_38` |
| 5、6、7、8 | `text_04`、`text_10`、`text_28`、`text_1c`，保留运行时换行 |

[像素换算](../../../src/io/project/cut_folder_root.cpp)对单位 0 计算 `数值 / 参考 DPI × 主 DPI`。参考值为零时返回零。单位 1、2、3、5、6 依次表示厘米、毫米、英寸、点和四分之一毫米。写入器用 binary64 中间值和 `legacy_rt_double_to_int` 换算像素。未知单位得到零，结果越界或非有限时失败。

```sh
paintman_process - sample.mng mng-write --mng-int 1 1280 --mng-int 2 960 \
  --mng-int 3 144 --mng-int 4 24 --mng-string 5 Project \
  --mng-string 6 3 --mng-string 7 12 --mng-string 8 7
paintman_process sample.mng - mng-integer --mng-tag 4
paintman_process sample.mng - mng-string --mng-tag 5
```

原生查询在首个匹配标签处停止。被跳过的载荷越过文件末尾时按未找到处理。遇到不完整的头、截断的目标载荷或有符号负跳距则失败。字符串最多读取 255 字节，返回首个 NUL 前的内容。整数查询接受至多 99 字节的前缀，跳过 ASCII 空白，读取可选正负号和连续十进制数字。`012` 得 12，`0x10` 得 0。缺失标签返回 false，存在但非数字时返回 true 并保留传入整数。溢出在赋值前抛错。

**改变载荷长度可能破坏后续记录。** 原生写入接口在原偏移覆盖第一条匹配记录的长度和载荷。把 `ABC` 改成 `Q` 会在下一条记录前留下 `BC`。缺失的标签追加到末尾。若要变长编辑并保留其余记录，应完整解码 `ManagementArchive`、修改记录、重新编码集合。`mng-write` 按参数顺序编辑私有字节，再原子替换文件。`mng-copy` 即使遇到无效尾部也逐字节复制。

## 解析模型路径

[路径转换](../../../src/io/project/cut_folder_model_path.cpp)按 Win32 路径拼写运算。实际使用的路径最多 259 个可打印 ASCII 字节，每个分量最多 255 字节，以反斜杠分隔。标志为零时原样使用解码后的路径。其他值会将冒号换成反斜杠，但保留 `C::` 这类盘符双冒号中的第一个冒号。盘符或 UNC 路径直接使用。开头的父目录分量逐级上移，内部的 `.` 和 `..` 保持原样。以下示例的根为 `C:\CUT\sub`。

| 存储路径 | 标志 | 解析路径 |
| --- | --- | --- |
| `C::foo` | 0 | `C::foo` |
| `C::foo` | 1 | `C:\foo` |
| `C:foo` | 1 | `C:\CUT\sub\C\foo` |
| `..:leaf` | -7 | `C:\CUT\leaf` |
| `a:..:b` | 1 | `C:\CUT\sub\a\..\b` |

保存时忽略 ASCII 大小写，在目标任意位置搜索根路径。未命中就写完整目标和标志 0。命中时计算相对路径，把反斜杠换成冒号，即使回退为绝对路径也写标志 1。计算相对路径时首字节区分大小写。以 `C:\Root` 为根，`C:\Rooted\a.bmp` 得到 `..:Rooted:a.bmp`，`c:\root\a.bmp` 得到 `c::root:a.bmp`。空绑定写空路径和标志 0，根本身写空路径和标志 1。调用方要另行检查文件是否位于指定目录内。

`mn6-model-paths --model-root 'C:\CUT'` 可以在不读图片的情况下解析路径。若档案中有下标 0 的模型，`mn6-model-repath` 可接受 `--model-bound-path 0 'C:\CUT\ref.tga'`，只修改该路径和标志。同一下标取最后一次指定的值。加载镜头时，非 Windows 平台将 `model_root` 映射到元数据文件的父目录。`model_locations` 中忽略大小写后首个完整匹配项优先，宿主目标为空表示禁用该映射。文件缺失会清空绑定，目录和未注册格式则保留路径。

## 读取或生成预览

```sh
paintman_process image.tga - model-thumbnail-info
paintman_process image.tga thumb.tga model-thumbnail
paintman_process image.tga with-preview.tga model-thumbnail-store
```

[缩略图读取器](../../../src/io/project/model_thumbnail.cpp)对大于 `0xA08` 字节的普通图像检查以 `RETAS` 开头的文件尾目录。八字节头后是 256 个小端条目，格式为 `u16 key, u32 length, u32 offset`。首个 `0xff07` 必须指向大端 `ff 07`，之后是载荷。缺少记录、范围无效或键前缀错误时返回无预览。普通图像是否分层只看有无键 `0xff06`。

载荷以 18 字节的 TGA 式头开始。宽高范围为 1–32767。偏移 16 的整个小端字必须为 8、24 或 32，描述符字节须为零。RLE 从下到上逐行重新开始。原样包读完声明的全部样本，再丢弃超出行宽的部分。重复包只读一个样本。BGR 和 BGRA 保留原通道。8 位图像为黑色，重复样本覆盖度为 `255-gray`，原样样本为 255。数据截断时报错。

CEL/DGA 使用文件标识和版本之后的首个预览段。每条记录为大端 `u16` 键和一个离屏图像段。首个键 1 提供原位深、DPI 和稀疏图块。缺少此键就没有预览。普通文件缺少可用预览时，可从 BMP/DIB、TGA、TIFF、SGI、PIC、PICT/PCT、LIF、PSD 合成图、RLA 彩色通道或 SKF 生成。

适配框为 128 × 96。一边填满，另一边按 binary64 最接近舍入先除后乘，截断后从两侧各减去相同的整数边距。因此 3 × 2 得到 128 × 86，1000 × 1 得到 128 × 0。零尺寸会返回存在但无光栅的结果，无法导出。每个轴按源尺寸 `S`、目标尺寸 `D > 0` 和输出下标 `i` 计算半开采样区间。

```text
begin = floor(i * S / D)
end = max(begin + 1, floor((i + 1) * S / D))
```

采样器对直通 BGRA 各通道独立使用 64 位累加和整数除法求平均，透明像素的隐藏 RGB 也参与计算。8 位按黑色加覆盖度处理，24 位强制 alpha 为 255，64 位取各通道高字节，1/2/16 位得到全零。输出为 32 位、144 DPI。编码器写出自底向上的类型 10 TGA，逐行 RLE，带 26 字节文件尾。[资源写入器](../../../include/retas/retas_resources.hpp)在替换或追加 FF07 之前检查全部范围和重叠。写入命令接受普通图像，已有有效预览时保留整个原文件。

保存已加载的镜头前，请检查 `model_failures`。[根目录写入器](cut-folders.zh.md)只保存成功载入的模型列表。

加载镜头通常会把生成的预览写回源图。只读或零尺寸时跳过写入。普通生成失败时保留模型并标为非图像。路径无效、预览读取错误或写入失败可能导致该模型被略过。可在 `model_failures()` 中查到原始零基下标。保留的绑定与模型列表一一对应，`selected_model` 保持文件中的原值。取消和分配失败会中止加载，已写入源图的内容仍然保留。

对应测试覆盖 [CT06 结构](../../../tests/mn6_archive_contracts.cpp)、[CF06 记录](../../../tests/cel_folder_contracts.cpp)、[管理记录编辑](../../../tests/management_file_contracts.cpp)、[模型路径](../../../tests/cut_folder_model_path_contracts.cpp)和[缩略图像素](../../../tests/model_thumbnail_contracts.cpp)。
