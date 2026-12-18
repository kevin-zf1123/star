# MN6 CutFolder 档案

英文权威：[MN6 CutFolder archives](../mn6-archive-contract.md)。

```cpp
Mn6Archive decode_mn6_archive(std::span<const std::uint8_t>,
    std::stop_token stop = {});
Bytes encode_mn6_archive(const Mn6Archive&, std::stop_token stop = {});
Mn6Archive make_mn6_archive(std::uint16_t kind,
    const std::array<Bytes, 9>& category_names);
```

这些接口传输 CutFolder `.mn6` 文件中的完整 CT06 档案。`Mn6Archive` 持有所有字符串、集合与未知后缀；解码只在调用期间借用输入。编码借用稳定的档案对象并返回独立字节数组。文件发布和输入对象同步由调用方负责。公开类型位于 `include/retas/mn6_archive.hpp`。

## 字节布局

全部数值采用 big endian。Section 为 `u32` 载荷字节数及对应载荷，长度不含四字节前缀；字符串为 `u16` 字节数及原始字节。文件以 `u32 0x43543036`（`CT06`）和 `u16 version` 开头，接受并保留 `0x0000..0x01ff`。随后依次为四个 section，末尾可有任意文件 tail。

| Section | 载荷 |
| --- | --- |
| RootInfo | scalar section、AnimationPaper section、根 suffix |
| Categories | 连续三组 `i32 count` 与 Category sections，随后 outer suffix |
| Models | `i32 count`、`i32 selected_model`、Model sections、outer suffix |
| PencilGroups | `i32 count`、连续的无包装 group header 与 Stroke sections、outer suffix |

RootInfo 的 scalar section 依次为 `u16 kind`、对象 `+04/+10/+1c/+28` 的四个字符串、`i32 +34`、`i32 +38`、字符串 `+48`、`i32 +54` 与 scalar suffix。`text_04` 等名称保留逆向所得字段身份。AnimationPaper 包含名字及 name suffix 的独立 section、BaseInfo section 和 paper suffix。

BaseInfo 中 16 个 Length 与其余字段的精确顺序为：

```text
Length[0], Length[1], i32 frame_mode,
Length[2..13], u64 scale_bits,
Length[14], Length[15], u64 dpi_bits, u64 dialog_dpi_bits,
i32 flags, suffix
```

每个 Length 为 `u64 value_bits`、`u32 unit`、`u64 dpi_bits`。Bits 表示 binary64；使用整数存储可保留负零、subnormal、无穷和全部 NaN payload，不求值也不验证页面几何。`0xfffffffe` 等原始 unit 原样保留。

Category section 依次包含 `i32 kind`、名字字符串、第二字符串、`i32 field_1c`、`u32 time`、`i32 child_count`。每个 child 独占一个 section，内含第一字符串、`i32 field_0c`、第二字符串和 `u32 time`。Child 与 Category 分别保留自己的 suffix；三组即使 count 为零也始终存在。

Model section 为 `i32 field_00`、`u32 time`、`+54/+60/+6c` 三个字符串、`+78/+7c/+80` 三个 `u32`、`i32 field_84`、图像路径字符串、`i32 relative_path_flag` 和 suffix。Selected model 与 relative flag 保留任意有符号值；time 是一个原始 `u32`。路径和资源标签保留嵌入 NUL、CR/LF 与任意窄字节。

每个 PencilGroup header 为 `i32 canvas_width`、`i32 canvas_height`、`i32 stroke_count`。Group 本身没有 section 前缀或私有 suffix。每个 Stroke section 包含 `i32 point_count`、`i32 width`、`u32 color`、`u16 coordinate_width`、点对和 suffix。恰好 `coordinate_width == 2` 时采用无符号 `u16 x/y`；其他值均采用有符号 `i32 x/y`。Raw 编码要求 width2 的两个坐标在 0–65535 内；其他 width 原样保留 discriminator，不统一改为4。

## 默认档案与 raw 保留

`make_mn6_archive` 创建 version0100，kind 由调用方提供。根字符串 `+10/+1c/+28` 为 `1`，`+04/+48` 与 paper name 为空；`+34/+38/+54` 为24/0/1。Selected model 为0，models 为空，恰好有一个640×480空铅笔组。三组 Category kind 分别为 `[0,1,2]`、`[3,4,5]`、`[6,7,8]`，名字从显式九元素资源输入复制；其他 category scalar 为0、time 为 `0xffffffff`、children 为空。

BaseInfo 的 frame mode 与 flags 为1、scale 为100、DPI/dialog DPI 为144。Length 的 `(value,unit,dpi)` 数组为：

```text
(720,0,144), (540,0,144), (0,0,144), (0,0,144),
(22.57,1,144), (16.93,1,144),
(2,1,144), (1.5,1,144), (2,1,144), (1.5,1,144),
(2.2,1,144), (1.65,1,144), (2.2,1,144), (1.65,1,144),
(720,0,144), (540,0,144)
```

每个 Length 保留 reference DPI 144：paper profile 临时值的 DPI 为0，条件赋值 `RCLength::operator=` 在源 DPI 非正时保留 Base 成员 DPI。Factory 直接复制标签字节，编码和 locale 由调用方选择。所提供的 PaintMan 资源包在 `PaintMan/share.sys` 的 `0x4ab0..0x4ab8` 保存标签，该文件没有 PE language identifier。API 接受空标签及不超过字符串上限的任意字节标签。

Raw 解码和编码保留全部已知字段、集合顺序、嵌套未知 suffix 与文件 tail；准入的未改档案可逐字节重编码。空铅笔集合保持为空。原版对象加载还会规范化 Length、处理字符串、替换已知类别名字、在 group count 非正时加入一组，并绑定 model 路径。原版保存固定 version0100 和 group 尺寸640×480，按有符号比较选择坐标宽度，可能把负坐标截为16位。这些对象级转换由 CutFolder owner 负责；raw codec 保留原始表示。

## 限制与错误

文件大小包括每个分段的前缀和尾部。字符串使用 16 位长度。类别、子项、模型、铅笔组和笔画共同累计记录数。各笔画共同累计点数。读取器拒绝负数，在分配前按每条记录的最小尺寸检查剩余字节。

截断字段/字符串、越出父 section、负数或不可能的 count、错误 magic 和不支持的 version 抛 `FormatError`；超大字符串、集合或 wire 抛 `std::length_error`；raw16位坐标越界抛 `std::invalid_argument`。编码器先校验并计数整个输出，再预留一个 vector，直接写 section；任何异常均丢弃私有结果。取消在开始、记录/点之间及返回前检查，抛 `std::runtime_error`；单次字符串和 suffix 复制受准入大小限制。

## CLI

```sh
paintman_process source.mn6 copy.mn6 mn6-copy
paintman_process source.mn6 - mn6-info
paintman_process - cut.mn6 mn6-create --mn6-kind 1 \
  --mn6-label-hex 4c4f --mn6-label-hex 4b4559 --mn6-label-hex 494e42 \
  --mn6-label-hex 53504543 --mn6-label-hex 5041494e54 --mn6-label-hex 4658 \
  --mn6-label-hex 4247 --mn6-label-hex 434845434b --mn6-label-hex 43414d
```

`mn6-copy` 严格解析并重编码完整档案后原子发布，支持同文件复制。`mn6-info` 将全部建模字段输出为 JSON：字节字符串和 suffix 使用 `_hex` 键，binary64 bits 为精确16位小写十六进制字符串，整数仍为 JSON 整数。Info 要求 output `-`，写入要求文件路径；copy/info 不接受选项。

`mn6-create` 要求 input `-`、一个 `--mn6-kind uint16` 和恰好九个依序的 `--mn6-label-hex`。每项包含偶数个十六进制数字；空 shell 参数表示空标签。该命令写出 constructor 默认档案文件；目录创建、CF06 child 和 companion MNG 分属其他 owner。输入及已有输出必须是普通文件，symlink、FIFO 和其他特殊文件在 stream 访问/替换前拒绝。解析、选项或编码失败保留旧输出。

## 依据与所有权边界

保存的 PaintMan Win32 给出 root serializer `4C51D0`（319429–319530）、AnimationPaper `41AA50`（43447–43483）、BaseInfo `4340E0`（84399–84598）、Category `4C7D50`（324169–324326）、child `4C54B0`（319802–319851）、Model `4C7220`（322945–323164）和 Stroke `4FFA60`（417170–417349）。完整 load/write 为 `4CBAB0`/`4C9A00`；root/paper constructors、`4CA490` 和 `4C9610` 给出默认元数据及集合数量。Base 构造 `433E40`（84181–84364）、paper profile `419FB0`（42498–42793）和 rcwCmn Win32 的 Length 条件赋值（73419–73445）给出 reference DPI 保留规则。`paintman_mn6_archive_contracts` 使用独立 BE framing 与字面量覆盖完整档案、字段偏移、浮点位、suffix、异常/count/size边界、默认值和实际 CLI 文件路径。

[MNG catalog](mng-catalog-contract.zh.md) 拥有 mode2 子目录发现，[CelFolder API](cel-folder-contract.zh.md) 拥有 child CF06 刷新/Close。[新根 owner](cut-folder-root-contract.zh.md) 接入 native New metadata 投影、目录创建和显式 MN6/MNG 保存。[模型路径 API](cut-folder-model-path-contract.zh.md)通过 core/CLI 解析 native ASCII 引用并序列化显式 bound path。[已有根 loader](cut-folder-root-load-contract.zh.md)投影 raw archive，准入 MN6/MNG 根，并通过[缩略图后端](model-thumbnail-contract.zh.md)绑定 image，含源图 thumbnail 自动发布。[持久子目录](cut-folder-children-contract.zh.md)保留 CF06 owner，[根引用 manager](cut-folder-root-manager-contract.zh.md)共享加载的根。Catalog 执行及 runtime Shell/alias provider 仍独立；raw archive 调用不访问图片或文件系统。证据来自原版静态 ASM 与重建 headless 测试，不覆盖原版执行、Windows、UI、鼠标或真实数位笔。
