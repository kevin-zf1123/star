# 原版偏好 host

英文权威：[Native preference host](../native-preference-host-contract.md)。

```cpp
static std::optional<NativePreferenceHost> NativePreferenceHost::open(
    const std::filesystem::path& root, std::string_view subkey, unsigned mode);
static std::optional<NativePreferenceHost> NativePreferenceHost::open(
    const std::filesystem::path& root, std::string_view encoded_subkey, unsigned mode,
    NativePreferenceEncoding encoding);
PrefLookupResult lookup(std::span<const std::uint8_t> label, std::size_t width);
PrefLookupResult lookup(std::span<const std::uint8_t> label, std::size_t width,
    std::uint64_t& used_work);
std::optional<Bytes> string_value(std::span<const std::uint8_t> label);
std::optional<Bytes> string_value(std::span<const std::uint8_t> label,
    std::uint64_t& used_work);
void append(const PrefRecord&);
void append_string(std::span<const std::uint8_t> label,
    std::span<const std::uint8_t> value);
void close();
```

`NativePreferenceHost` 实现目录树上的有界显式代码页 `RCRegKey` profile。`Tool\LineSmoothTool` 这类 owner 对应 `root/Tool/LineSmoothTool/pref.pff`。原生 DBCS pair 之外的反斜杠和冒号分隔普通相对组件。三参数 overload 保留 ASCII20127；显式 overload 将指定代码页固定用于 Open、延迟读取和 Close，不推断机器 locale，也不向 `pref.pff` 添加编码标记。`mode & 1` 选择读取，优先于 `mode & 2`，所以 mode3 为读取；两个 bit 都没有则拒绝。

## 读取

读取时 owner 目录不存在返回 `nullopt`。目录存在但文件缺失或为空时，Open 成功，getter 返回缺失。Open 保留输入 stream 和当时的文件长度；首次 getter 将非空文件装入拥有的 bytes，之后复用。Open 时缺文件或长度为零的 host，直到重新 Open 都保持该状态。

每次 getter 从零扫描，完整消费 u16 声明的 label，执行下述 archive 字符串转换，再比较结果 C string。解码后空 label 在读取 payload count 前停止。首个匹配 label 决定结果。数值 lookup 按有符号 count 校验要求的宽度；不匹配返回 `WidthMismatch`，不读 payload，也不找后续重复项。匹配的字符串 getter 则使用无符号 u16 count，可以大于32767。数值 `Found` 的 payload 借用已加载 bytes，直到 Close 或析构。

跳过不匹配记录使用非负 signed i16 count；正数 seek 超出文件返回缺失，零 payload 可以跳过。负数跳转按现代安全策略拒绝。

## Archive 字符串

读取将完整声明的 wire string 放入零填充可变缓冲区。对每个可达 CR，原版 `ReadString` 检查其后第二个 byte；非零时把紧随的 C string 右移一位，不复制终止 NUL。随后将 CR 后一个 byte 写成 LF。遍历按修改后的当前 NUL 停止，可能覆盖最后一个字符，也可能暴露原 NUL 后的字节：

| Wire bytes | 读取结果 |
| --- | --- |
| `CR X` | `CR LF` |
| `CR X Y` | `CR LF X Y` |
| `A CR LF B` | `A CR LF LF B` |
| `CR NUL Y` | `CR LF Y` |
| `CR A B NUL Y` | `CR LF A B Y` |
| `A NUL CR Y` | `A` |

写入消费原始输入 C prefix，每个 CR 删除其后一个 byte，不要求该 byte 为 LF。末尾 CR 会让原版扫描越过终止符，因此重建版拒绝。`append_string` 将空值写成单个空格，`string_value` 将这一精确 sentinel 还原为空。数值 payload 保持 opaque。默认 ASCII profile 拒绝可变缓冲遍历中实际到达的高字节；未触及的 NUL suffix 或到达前已被覆盖的 byte 不涉及 locale 解释。其 writer 在 CR 收缩前验证整个 C prefix。显式非 ASCII profile 保留任意高字节，包括不完整字符；archive API 操作 native bytes，不把它们当作 Unicode 字符串。

## 显式编码与原生比较

`NativePreferenceEncoding{code_page}` 支持20127（ASCII）、932、936、949、950、1361、1252、65001。五种 DBCS profile 使用恢复的 CRT 表：

| 代码页 | Lead bytes | Trail bytes |
| --- | --- | --- |
| 932 | 81–9F, E0–FC | 40–7E, 80–FC |
| 936 | 81–FE | 40–FE，包含7F |
| 949 | 81–FE | 41–FE |
| 950 | 81–FE | 40–7E, A1–FE |
| 1361 | 81–D3, D8–DE, E0–F9 | 31–7E, 81–FE |

Archive CR 处理只检查 byte0D；它在上述表中既非 lead 也非 trail，因此即使紧随 lead，CR 展开/收缩仍按字节进行。数值 payload 保持 opaque。

Label equality 复现 `__mbscmp`：lead 后接非零 byte 时合为一个16位字符，不验证 trail；末尾 lead 视为字符0。因此932/936下 `41 81`、`41 82`、`41` 相等，1252下不同。只含末尾 lead 的非空 stored label 可匹配空 query，而真正空的 stored label 仍在比较前终止扫描。大小写有别，Close 对 pending 与旧 label 的比较使用同一规则。65001 profile 按原始字节比较，对应旧 CRT 成功初始化且 CPINFO 没有 lead bytes 的条件；它不验证 archive UTF8，也不证明所有原版 Windows 安装都提供该代码页。

Open 在识别分隔符前执行恢复的 `rtIsDoubleByteCheckEx` probe，保护组件中的 CP932 `83 5C`。创建任何目录前，每个组件都必须无替代、无字节变化地解码再编码。Host 使用解码的 Unicode 构造 filesystem path，拒绝分隔符/control character、空组件、`.`、`..`。Root 已是宿主 `filesystem::path`，不重新按 ACP 解码。损坏、有歧义或不可表示的路径文本会拒绝，即使原始 archive label/value 可以保存这些 bytes。

`encode_native_preference_text(utf8, encoding)` 和 `decode_native_preference_text(bytes, encoding)` 使用宿主编解码器。转换必须完整往返，拒绝替代或丢失字符，不执行归档文件的回车转换。只接受表中明确列出的代码页。Windows 转换 API 的输入长度必须能以 `int` 表示，iconv 输出缓冲按需增长。写入方另行检查目标字段的编码后长度。

## 追加与关闭

Write Open 创建 owner 目录。Append 保留调用顺序和重复项。仅写 host 的 getter 返回缺失，包括本 host 已 pending 的值。

Reader Close 释放 stream 和已加载内存。Writer 没有 pending bytes 时，Close 不触及目标，包括缺文件和损坏旧 bytes。有 pending 时，输出先放全部 pending bytes，再扫描目标当前旧文件。旧 label 为空或 signed payload count 非正时停止；正数记录若被 pending 同名项匹配则遮蔽。Pending 查找自身也在首个空 label 处停止，所以 pending 空 label 后的记录仍写出，但不遮蔽旧项。

未遮蔽旧 label 解码后重编码，payload bytes 精确保留；未遮蔽旧重复项保持顺序。已遮蔽的正数 payload 可以直接跳过 EOF，未遮蔽的截断 payload 则拒绝。完整合并候选在原子替换前准备完毕；失败保留旧文件、pending bytes 和 open writer，允许显式重试。成功 Close 释放 pending 存储，可重复调用。析构释放资源，不隐式写入。

## 生产入口与限额

`load_shape_tool_preferences`、`load_polyline_tool_preferences`、`load_line_tool_preferences`、`load_line_smooth_tool_preferences`、`load_gradation_tool_preferences`、`load_stamp_tool_preferences` 和 `load_consecutive_fill_preferences` 的 native overload 通过 native lookup 读取 typed 二进制字段。一次完整 load 的所有查询共享工作量预算。三参数 `lookup` 接受累计计数，拒绝超过限额的初值，在成功和异常退出时均回写已消耗工作量；双参数 overload 每次使用新预算。

对应 `append_*` 按 schema 顺序追加完整字段片段，由调用者负责 Close。这些 owner 的值都是二进制数值 payload。字段缺失或首个匹配项错宽时保留 current。Gradation 的 `NodeNum` 缺失或错宽时保留当前 stop 数，新 stop 初始化为 position0 的 opaque black，非法计数拒绝。BFIL 的 `ListSize` 缺失或错宽时先取零，再补足七个白色行；`BatchItemShowDialog` 仅在精确等于1时载入为1。其他 integer、color 和 IEEE payload 位保持原样。

| Native CLI 命令 | 相对 owner 路径 |
| --- | --- |
| `shape-prefs-native` | `Tool/ShapeTool/pref.pff` |
| `polyline-prefs-native` | `Tool/PolylineTool/pref.pff` |
| `line-prefs-native` | `Tool/LineTool/pref.pff` |
| `line-smooth-prefs-native` | `Tool/LineSmoothTool/pref.pff` |
| `gradation-prefs-native` | `Tool/GradationTool/pref.pff` |
| `stamp-prefs-native` | `Tool/StampTool/pref.pff` |
| `consecutive-fill-prefs-native` | 显式 `--pref-subkey` 后加 `/pref.pff` |

```sh
paintman_process input-root output-root shape-prefs-native --create-line -2
paintman_process input-root output-root line-smooth-prefs-native --smooth-level 7
paintman_process - output-root gradation-prefs-native --empty-stops
paintman_process input-batch-set output-batch-set consecutive-fill-prefs-native --pref-subkey 'BatchList1\BatchItem2' --fill-row ffffffffffffffff -3 5 -9
paintman_process output-root - pff-close-native
```

表内 native 保存命令及 `pff-close-native` 接受上述数值的 `--pref-code-page`，默认20127保持旧调用。CLI 边界的 `--pref-subkey` 为 UTF8，在 Open 前编码；LineSmooth 两次 Close 使用同一 encoding。每个 native 保存命令还接受对应按文件工作的 `*-prefs` 选项。偏好 flag 保留 signed integer，像素和物理宽度字段可同时设置。显式选项覆盖载入值。命令先关闭输入 reader，再打开输出 writer；Close 合并输出根目录当前旧文件，不复制其他输入根目录中的未知项。按文件工作的命令保持 ExactRaw 匹配及其自身合并行为。

BFIL 编辑一个显式选择的 item 叶。以 BatchSet 目录为根时，native 叶 subkey 为 `BatchListN\BatchItemN`，索引从1开始；以全局偏好目录为根时，为 `BatchSet\BatchListN\BatchItemN`。命令接受安全的相对 subkey，不推断或验证父级 `BatchItemKindN`，不创建父级元数据或改变 list/item 数量。`pff-close-native` 接受可选 `--pref-subkey`，默认 `Tool\LineSmoothTool`，只执行 write Open 和无追加 Close。

LineSmooth owner 保存使用 `save_line_smooth_tool_preferences(root, settings)`：先 Open、追加并 Close 五个基类字段，再独立 Open、追加并 Close 三个派生字段。最终顺序为 `SmoothLevel, SmoothCorner, WholeLine, PenType, PenWidthMm, PenWidthPx, PressureOn, SyncViewScale`，随后是未遮蔽旧项；旧 label 经历两次 Close 转换。每阶段单独发布，显式 Close 失败会停止后续阶段；派生阶段失败时，成功的基类阶段仍保留在磁盘上。传播错误是现代策略，原版析构会吞掉 Close 异常。单 host 的 `append_line_smooth_tool_preferences` 仍是先基类、后派生顺序的字段片段原语。

宿主检查文件及归档大小、可达记录数和累计扫描与复制工作量。原生类型加载的完整字段序列共享这些计数。Label 和字符串写入的 C prefix 最多65535 bytes，编码后 payload 最多32767 bytes。匹配字符串读取使用完整 u16 count，查询最多131070 bytes，可覆盖 archive CR 展开。Root NUL、空/遍历/绝对 subkey 组件、正斜杠、control character 和无效或无法往返的 subkey 编码在创建目录前拒绝。ASCII20127 继续拒绝非 ASCII subkey。

三参数 Open 与两参数 LineSmooth save symbol 保留 ASCII 行为。扩展后的 C++ host 类型要求 consumer 重编；已有持久语法不变。已映射 GUI owner 使用[应用偏好适配](application-preferences-contract.zh.md)，现代窗口布局仍使用 QSettings。自动偏好树发现、其他 owner 接入、显式集合外的代码页和原版不安全失败效果各有独立边界。[颜色 coordinator](color-workflow-contract.zh.md) 将显式编码传给 Palette/AppColor/Chart A–E，提供 Chart ACP 引用到宿主路径的桥，并接入其 PFF CLI 与 ColorReplace leaf consumer。[BatchSet coordinator](native-batch-set-preferences-contract.zh.md) 保留 raw ACP model，提供显式 encoding overload 与严格文件系统转换；runtime/native CLI 将策略贯穿 MNG/CF06 consumer。独立 `cf6-write`、`cf6-refresh`、`mng-catalog` 接受显式代码页；raw CF06 copy/info、CutFolderRoot、Score SWF 保持各自 profile，完整 locale catalog 比较仍要求 provider。

BatchSet 的 native 集合接口通过同一 host 读写全局根下的 root/list/item：missing目录压缩，Input字符串复用及focus更新，逐item/list/root关闭；numeric/string/BFIL共享全树预算。见[Native BatchSet偏好](native-batch-set-preferences-contract.zh.md)。机器默认、目录/catalog规范化及其他kind仍有独立边界。

## 依据与检查

合同来自保存的 x86 rcwCmn Win32：`RCRegKey::Open`、`SearchLabel`、`LoadPref`、`Close`，以及 `RCArchive::ReadString` / `WriteString`。Open 和 SearchLabel 地址分别为 `1053CA80` / `1053CFD0`。ReadString 可变缓冲分支位于20334–20373行；分配清零依据为 rtwUtl Win32 的277–294和383–401行。Owner 保存依据 PaintMan `55D8B0`（Shape）、`55A780`（Polyline）、`552160`（Line）、`58C410`（Gradation）、`56F3F0`（Stamp），以及 `69D240` / `6ABD60` / caller `6AE420`（BFIL）。LineSmooth `583AA0` 在打开自己的 key 前先调用独立基类 saver `57AD20`；保存的 ASM619892–619933 和634226–634259行证明两次 Close 阶段。

Locale 规则另据 rtwUtl Win32 及61383–61405的 CRT 表，和 rcwCmn Win32 一致。原 DLL 的 `1057CF49–1057CFDC` 反汇编提供导出 ASM 折叠的 `__mbscmp` 函数体。Open 分隔符处理在 rcwCmn Win32，ReadString/WriteString 字节遍历在20282–20370及20482–20516。

`paintman_native_preference_host_contracts` 检查非 ASCII 路径往返、DBCS 分隔符保护、末尾 lead label alias、raw CR/NUL bytes、LineSmooth 两次 Close 的未知 label 保留、显式 CLI encoding，以及独立 wire 字面量、重复/宽度与停止规则、CR/NUL 分支、文件/缓存生命周期、无 pending Close 不触及文件、失败关闭重试、分配边界及真实 CLI 保存重开。`paintman_native_preference_owner_contracts` 检查独立 owner 字节字面量、NUL/宽度规则、动态 count、累计预算、LineSmooth 两阶段输出与部分失败、实际 CLI 覆盖/保存/重开和 BFIL 叶隔离；现有 owner 套件保护 ExactRaw 路径。证据属于静态重建和本地文件系统/CLI 检查，不证明原版执行、locale parity、Windows、鼠标或实体笔行为。
