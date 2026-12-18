# CelFolder 元数据与目录刷新

英文权威：[CelFolder metadata and directory refresh](../cel-folder-contract.md)。

```cpp
#include "retas/cel_folder.hpp"

// 以下类型与函数位于 retas 命名空间。
struct CelFolderRecord {
    Bytes filename, number;
    std::int32_t position;
    Bytes suffix;
};
struct CelFolderMetadata {
    std::uint16_t version{0x100};
    std::int32_t field_70{10}, field_74{1};
    std::vector<CelFolderRecord> records;
    Bytes body_suffix, file_suffix;
};
CelFolderMetadata decode_cel_folder_metadata(
    std::span<const std::uint8_t>, std::stop_token stop = {});
Bytes encode_cel_folder_metadata(const CelFolderMetadata&,
    std::stop_token stop = {});
CelFolderIndex load_native_cel_folder_index(
    std::span<const std::uint8_t>, std::stop_token stop = {});
Bytes save_native_cel_folder_index(const CelFolderIndex&,
    std::stop_token stop = {});
```

raw codec 拥有全部解码字节，包括未知 suffix。native 投影在 `CelFolderIndex` 中拥有原始 ACP `CelFolderEntry` 字符串、有符号位置和两个有符号目录字段。`CelFolder` 拥有一个目录路径及其刷新后的索引；调用方通过 `index()` 读取，用 `close()` 完成待写入内容。调用同步执行，与其他目录写入者的协调由调用方负责。

## CF06 framing 与文本

文件以大端 `u32 0x43463036`（`CF06`）及 `u16 version` 开始，接受版本 `0x0000..0x01ff`。section 为大端 `u32` 字节长度及对应 body。外层 section 依次保存 `i32 field_70`、`i32 record count`、`i32 field_74`，再保存各记录的 section。每条记录包含 `u16` 长度及 filename 原始字节、另一个 `u16` 长度及 number label 原始字节、`i32 position`。所有整数均为大端；默认空文件为 22 字节。

raw decode/encode 保留版本、字节字符串、内嵌 NUL、高位字节、记录 suffix、外层 section suffix 及文件 suffix，要求 section 边界完整、count 非负。native load 只投影已知字段；native save 写版本 `0x0100` 和已知字段，丢弃全部 suffix。`field_74` 的产品语义尚未确定，因此保留其数字身份。

native 字符串使用共享的 RCArchive 行为，既有 overload 默认 ASCII20127。load 遍历到首个可达 NUL，并执行原版 CR 覆盖/移动顺序：wire `CR X` 变为 runtime `CR LF`，`CR X Y` 变为 `CR LF X Y`；移动可能暴露原 NUL 之后的字节。save 取首 NUL 前缀，并丢弃每个 CR 紧随的一个字节，无论该字节是否为 LF。默认 profile 拒绝可见非 ASCII，所有 profile 均拒绝 runtime 尾部 CR；raw transport 可用于任意窄字符字节。

## 显式代码页

Native index load/save 在 stop token 后接受 `NativePreferenceEncoding`；`CelFolder::open(directory, extensions, budget, stop, encoding)` 将该策略保留到刷新、move 和 Close。`cel_folder_number(filename, encoding)` 消费同一 raw ACP 字符串。默认 overload 和未指定代码页的 CLI 使用 ASCII20127。BatchSet 环境通过 MNG options 显式传递代码页。

Archive 投影保留原始高字节及 CR/NUL 行为；实际 filename 在存在性检查时严格解码为 Unicode 宿主 component，发现的新文件名严格编码回 ACP。无法无损往返或含控制字符/分隔符的名称拒绝，不能当作缺失后删行。纯 raw codec 不受代码页影响。

编号 helper 在识别最后点号和 MakeUpper 时跳过 native double-byte probe 命中的位置；只对单字节 ASCII a..z 转大写。数字反扫仍逐 byte，包括可能的 trail 数字。后缀扫描跳过双字节且不占输出槽；其余 byte 占一个槽，只有 A..Z/0..9/+- 写入，最终暴露最多两槽的 C-prefix。例如 CP932 `A12ソb.cel` 得到 `12B`，`A12!b.cel` 得到 `12`。依据 PM ASM320307–320493、323481–323556及SDK127989–128044。

## 目录所有权与写回

```cpp
auto folder = retas::CelFolder::open(directory, image_extensions);
const auto& entries = folder.index().entries;
// 在 folder 存活期间使用 entries。
folder.close();
```

`open()` 要求目录已存在，并使用其中的 `cfinfo.cf6`；已有元数据必须成功载入。刷新先删除命名路径已不存在的旧行。仍存在的路径保留原行、重复项、标签、位置及顺序，包括隐藏路径、目录和不支持的文件类型。新 basename 与保留名称的比较区分大小写。

刷新按 host 的发现顺序枚举直接子项，新候选要求为可见普通文件。`.lnk`、`.tsf` 在查询扩展名集合前排除。CEL/DGA 候选执行原版 archive probe：匹配 `CCEL`/`CDGA` magic、版本不大于 `0x01ff`，跳过两个 section，再读取图层列表前缀。命中 `0x10040000` family 时立即准入；正常结束扫描也准入；header 或已访问 section 畸形时拒绝该候选。probe 仅读取需要的前缀与跳过 section 的长度。其他图片按调用方提供的 registry class-1/flag-`0x10` 扩展名集合准入，比较忽略大小写，集合值不带前导点。

第一个追加行的位置为零，后续行取最后存活行的位置加一，采用 int32 位回绕。仅对后续行，在 `field_70 <= new_position` 时把 `field_70` 更新为同样回绕的 `new_position + 1`。标签 helper 取大写文件 stem 中最右数字串，规范化前导零，把正数限到 6000，并保留其后最多两个连续位置上的 `A..Z`、`0..9`、`+`、`-`；零或无数字时标签为空。例如 `A001a.cel` 得到 `1A`，`x6001ab.PNG` 得到 `6000AB`。

元数据缺失时在 `open()` 内发布，包括空目录。已有元数据的刷新在显式 `close()` 前只修改 owner 的索引。clean Close 保留原文件全部字节；dirty Close 使用 native 序列化后原子替换。只读元数据抑制写入、清 dirty，并设置 `write_suppressed()`。写入或取消失败保留待写状态，可再次 Close；成功 Close 幂等。move 转移待写状态并关闭源对象；析构或覆盖 owner 均无隐式 I/O。若 move assignment 的目标 owner 有需要保留的待写内容，调用方先完成该目标。

## CLI

```sh
paintman_process - cfinfo.cf6 cf6-write \
  --cf6-field70 10 --cf6-field74 1 --cf6-entry A001.cel 1 0
paintman_process cfinfo.cf6 - cf6-info
paintman_process cfinfo.cf6 copy.cf6 cf6-copy
paintman_process /path/to/cel-folder - cf6-refresh --cf6-image-extension png --pref-code-page 932
```

`cf6-write` 在输入为 `-` 时创建默认模型，否则载入 native 投影。有符号字段选项覆盖对应值；只要提供任何 `--cf6-entry filename number position`，就按参数顺序替换整个集合，省略则保留载入集合。命令接受 native host 显式集合内的 `--pref-code-page`，默认20127。`--cf6-entry` 参数为 UTF8，完整解析选项后按最终策略编码一次，不受代码页选项位置影响。每个参数编码后的长度必须能写入无符号 16 位字段，最多 65,535 字节。从文件载入且保留的条目仍为 native bytes，不重复编码。整次命令先准备私有字节再原子发布，包括同文件写入。`cf6-copy` 严格解码并无损重编码 raw 字节；`cf6-info` 要求输出 `-`，以十六进制报告原始文本。copy/info 不接受任何选项，包括代码页；它们独立保留 raw 字节语法。

`cf6-refresh` 要求输入目录、输出 `-`，接受重复扩展名及 `--pref-code-page`，用所选策略显式关闭刷新后的 owner。JSON 包含 `created`、`pending_write_before_close`、`write_suppressed`、`records` 和 runtime entries。JSON 的 filename/number 严格解码为 UTF8；全部条目解码并生成 JSON 后才执行 Close。因此保留的非法 number 会在 dirty 旧索引发布前拒绝，被 prune 的条目不参与显示解码。准备报告时检查累计 JSON 大小，在 Close 前拒绝计数溢出。新文件已在 Open 中发布，所以其 pending 标志为 false；refresh 不为全部 Open 副作用提供事务回滚。

## 上限与依据

记录字符串和原生 C 前缀须符合 16 位字节计数字段。记录数须符合有符号字段和每段的剩余字节。投影与刷新检查累计工作量和存储是否溢出。登记名称和每个可见普通文件名都须是安全的单个路径分量，包括未登记扩展名的文件。可用路径长度由文件系统决定。数字解析超出正 int32 时拒绝。遍历记录、移动字符串和发布前均检查取消。

接受 `CelFolderBudget&` 的 Open overload 在相关子目录载入间累计 used work 与分配估值；[MNG catalog](mng-catalog-contract.zh.md) 在各根与 Output owner 间共享它。已有元数据和已有发布目标须为普通文件，FIFO 等特殊元数据在 stream Open 或替换前拒绝。元数据 symlink 拒绝，新枚举的 symlink 跳过；POSIX 点文件映射为隐藏，macOS 另检查 `UF_HIDDEN`。POSIX 只读映射为全部 write permission bits 均缺失，Windows 代码使用文件属性。严格 section、资源上限、安全名称、原子替换与显式 Close 是现代策略；原版析构会写 dirty 内容。Windows 文件系统/locale 行为、插件异常路径、并发目录修改、MN6 根准入、CT06 archive 及完整 CutFolder/BatchSet catalog 发现不在此 API 内。

保存的 PaintMan Win32 覆盖 serializer `4C8A20`（325708–325917）、Open `4CCE40`（332677–332806）、refresh `4C85E0`（325224–325615）、writer `4CB020`（329688–329751）、析构 `4CCD00`（332519–332586）、数字 helper `4C7810/4C5910/4C5BA0` 和分类 `4A7E50/4A8170/43B6F0`。rcwCmn Win32 确定 archive 字节序及字符串处理（20176–20579）。`paintman_cel_folder_contracts` 覆盖独立 BE 字面量、畸形 framing、native 字符串、分类、刷新顺序、写入时机、move/失败重试、只读与真实 CLI I/O。这些是静态逆向及重建 headless 检查，不证明原版执行、Windows、UI、鼠标或真实数位笔 parity。

`paintman_batch_locale_contracts` 还检查 ACP CF06 自动创建、旧行刷新、DBCS 编号及 move 后 Close，并通过真实 BatchSet 文件执行消费这些路径。独立 CLI 用例覆盖 native 创建/编辑/刷新、UTF8 JSON、编码字节限额、报告准入、dirty 写入保护、raw copy/info 和默认 ASCII 拒绝。
