# CutFolder 管理文件

```cpp
struct ManagementRecord {
    std::uint32_t tag;
    Bytes payload;
};
using ManagementArchive = std::vector<ManagementRecord>;
ManagementArchive decode_management_archive(
    std::span<const std::uint8_t>, std::stop_token stop = {});
Bytes encode_management_archive(
    std::span<const ManagementRecord>, std::stop_token stop = {});
Bytes make_management_file();
std::optional<std::string> management_string(
    std::span<const std::uint8_t>, std::uint32_t tag, std::stop_token stop = {});
bool management_integer(std::span<const std::uint8_t>, std::uint32_t tag,
    std::int32_t& current, std::stop_token stop = {});
void set_management_string(Bytes&, std::uint32_t tag,
    std::string_view value, std::stop_token stop = {});
void set_management_integer(Bytes&, std::uint32_t tag,
    std::int32_t value, std::stop_token stop = {});
```

这些函数读写 RETAS CutFolder 的 `.mng` 管理字节。原始档案拥有各条记录的 payload；native getter 仅在调用期间借用输入，返回拥有自身存储的字符串或修改传入整数。setter 准备好替换内容后修改调用方拥有的字节向量。文件发布由调用方负责，CLI 使用原子替换。

## 记录语法与创建

文件由连续的 `u32LE tag`、`u32LE payload length` 和相应数量的 payload 字节组成，无对齐填充。原始 codec 保留未知 tag、重复项、零长度 payload、内嵌 NUL 和任意字节值，接受空流，并要求输入的全部记录 framing 完整。

native 创建恰好输出 `00 00 00 00 01 00 00 00 30`，即 tag 0 中的十进制字符串 `0`。Windows 实现把 application 与文件类型标识作为打开文件的参数传入，它们不进入该格式的字节流。native 查询从偏移零开始，接受没有 tag 0 或没有固定顺序的记录。

CutFolder writer 先创建，再依次写整数 tag 1–4 和字符串 tag 5–8。tag 1/2 是宽高像素值，tag 3 是整数 DPI，tag 4 是 CutFolder 的 rate 字段。调用方在提供整数前完成 Length 与 DPI 投影。四个文本 tag 保留其 native 数值身份：读取器将 5/6/8/7 分别赋给对象偏移 `+0x0C/+0x18/+0x24/+0x30`。API 不推断文本字段名称，也不转换编码。

## Native 查询与编辑

扫描在读取长度和后续记录前返回第一个匹配 tag。未知项按声明长度前进；未匹配 payload 越过 EOF 时返回缺失。已访问到的不完整 header 和已匹配但不完整的 payload 拒绝。字符串 getter 读取完整且准入的 payload，再返回首个 NUL 之前的前缀。零长度 payload 是查找到的空字符串；CR、LF 与高位字节均保留原值。

`management_integer` 实现 native `sscanf("%d")` 的 ASCII 十进制子集：跳过 ASCII 空白，接受可选正负号和十进制数字，忽略尾随文本。因此 `012` 为 12，`0x10` 为 0。存在但为空或非数字的值返回 true 并保留 `current`；缺失 tag 返回 false 并保留它。溢出在赋值前抛出。整数写入为无终止 NUL 的有符号十进制 ASCII。

setter 使用输入字符串的首 NUL 前缀。tag 缺失时，在字节向量的物理末尾追加 tag、长度与 payload；tag 已存在时，仅在原偏移覆盖首个匹配项的长度与 payload。除非新内容越过旧文件末尾，否则文件总长度不变；后续记录仍留在原来的字节位置。例如把三字节 `ABC` 改成一字节 `Q`，会在新值与后续记录之间留下 `BC`，native 后续查询因此可能找不到该 tag。旧匹配项缺失长度字段时也采用这一定位规则。完整 raw decode 可以拒绝经变长 native 编辑生成的流。

读取、写入和原生搜索检查文件大小与已访问记录数。追加前计入新记录。native 字符串读取最多 255 wire 字节，写入最多 255 C-prefix 字节，对应原版 256 字节局部缓冲；整数查询额外限制为 99 C-prefix 字节，对应其调用方的 100 字节缓冲。负向 native seek 长度、十进制溢出、不完整短读和取消均显式抛出。这些检查替代原版不安全的缓冲越界、短读未初始化数据及回退扫描行为。setter 在修改字节前完成准备与验证，异常保留输入；在记录之间和修改前检查取消。

## CLI

```sh
paintman_process - cut.mng mng-write \
  --mng-int 1 125 --mng-int 2 125 --mng-int 3 72 --mng-int 4 24 \
  --mng-string 5 CodexSwf --mng-string 6 1 --mng-string 7 1 --mng-string 8 1
paintman_process cut.mng - mng-integer --mng-tag 4
paintman_process cut.mng - mng-string --mng-tag 5
paintman_process cut.mng copy.mng mng-copy
```

`mng-write` 在输入为 `-` 时创建 tag 0，否则读取指定文件。重复的 `--mng-string tag text` 与 `--mng-int tag int32` 按命令行顺序执行，最多 1024 项。CLI 文本接受最多 255 ASCII 字节，core 接受 native 窄字符字节。整个命令先修改私有字节，再原子发布，包括同文件写入。后续编辑失败时，现有输出保持不变。这是现代整命令发布策略；native DLL 为每项操作分别打开并写文件。

查询要求输出为 `-`，且指定一个 `--mng-tag uint32`。字符串 JSON 报告 `found` 与 `value_hex`，保留任意可见字节；整数 JSON 报告 `found` 与 `value`，调用方初值为零。`mng-copy` 不接受选项，逐字节保留上限内的全部输入，包括不完整或 opaque 尾部，不验证完整流。

## 范围与依据

API 实现管理文件 framing、查询、native 字节编辑及 headless 文件写入。[CelFolder API](cel-folder-contract.zh.md) 拥有 CF06 子目录元数据与刷新/写回时机；[MNG catalog](mng-catalog-contract.zh.md) 拥有 mode2 发现/排序及显式 BatchSet Output 环境规范化。MN6/CT06 根准入与档案、根创建及 catalog 文件执行由独立模块负责。此扩展名不表示动画 PNG MNG。

保存的 rtwUtl Win32 覆盖扫描 `110099A0`（16044–16139）、字符串/整数写入（16150–16346）、查询（16357–16509）与创建（16610–16660）。PaintMan `4C6640` 按顺序写九个 tag（321673–322025），`4CBAB0` 读取管理值（330789–330965）。已有 94 字节 `SWFCUT001.mng` 的静态字节检查佐证记录语法。`paintman_management_file_contracts` 使用独立 LE 字面量、畸形/上限用例、native 原位覆盖 oracle，以及真实 CLI 创建、查询、复制与编辑。依据不包含原版执行、Windows、UI、鼠标或真实数位笔验证。
