# Native BatchSet 偏好

英文权威：[Native BatchSet preferences](../native-batch-set-preferences-contract.md)。

```cpp
struct NativeBatchSetDefaults {
    std::optional<std::string> open_folder, layer_name, output_path;
    std::optional<std::int32_t> number_kind, number;
};
BatchSet load_native_batch_set_preferences(
    const std::filesystem::path& preference_root,
    const NativeBatchSetDefaults& defaults = {}, std::stop_token stop = {});
void save_native_batch_set_preferences(
    const std::filesystem::path& preference_root, const BatchSet&,
    std::stop_token stop = {});
```

接口通过 [native 偏好 host](native-preference-host-contract.zh.md) 投影和保存 全部32个 native factory kind（1至35，排除12、13、14）。根参数是全局偏好目录；叶位于 `BatchSet/pref.pff`、`BatchSet/BatchListN/pref.pff` 和 `BatchSet/BatchListN/BatchItemN/pref.pff`，物理索引从1开始。[BatchSet 档案与文件执行接口](../batch-set-contract.md) 独立拥有完整目录快照、ExactRaw 记录及整树发布策略。

## 显式编码与文件系统路径

load、environment-load、save 均有在 stop token 后追加 `NativePreferenceEncoding` 的 overload；既有 overload 使用 ASCII20127。同一策略贯穿全部 root/list/item/global-provider host、原始字符串转换、标签比较和 Close。`BatchSet`、`NativeBatchSetDefaults` 保留 native ACP bytes；纯投影/复制不解码路径、不检查存在性、不替换不完整字符。Raw 目录档案保持独立的 ASCII 编辑 profile。

```cpp
retas::NativePreferenceEncoding encoding{932};
auto set = retas::load_native_batch_set_preferences(root, {}, {}, encoding);
retas::save_native_batch_set_preferences(destination, set, {}, encoding);
retas::BatchSetRuntime runtime;
runtime.text_encoding = encoding;
auto result = retas::execute_batch_set_files(set, 0, runtime);
```

只有实际消费的文件系统字段经过严格 ACP/Unicode 桥。存储的 Output Path 在存在性检查前解码，转换或映射错误拒绝，不触发 Documents 回退。宿主 Documents 路径和首个 catalog basename 编码回 ACP 后进入返回模型。输入文件/目录、编号前缀、镜像 stem、sequence 路径使用同一策略；回调和 catalog 路径是 Unicode 宿主路径。文件执行随 handles 冻结编码；Output2 忽略未消费的输出字段，Source3 不消费路径，current-document 执行忽略 Input/Output 路径。

转换桥拒绝无效/有损转换、NUL/CR 及文件路径中的 control character。POSIX 上解码后的反斜杠、冒号、开头 `//` 需要外部 Windows 路径映射，在访问文件系统前拒绝。CP932 `83 5C` 仍是字符 `ソ`，不作为分隔符。资源、symlink、identity、过期状态和逐文件发布规则继续适用；显式编码不提供任意 Windows 文件系统等价性。

环境载入将编码传给 MNG 和 CF06。刷新及 Close 保留存储名称的 ACP 字节。保留目录优先级、编码单元回退和 Windows Shell 排序见 [MNG catalog 合同](mng-catalog-contract.zh.md)。

## 载入集合

每个 count 在首次 native lookup 前初始化为零。缺失、错宽或 signed 非正 count 不执行循环。缺失 list/item 目录会跳过；目录存在但没有 `pref.pff` 时创建实际对象并使用范围内默认值。先查 kind，再 Open 子目录，只有 Open 成功才检查 kind 准入。已存在的 item 若不属于 native factory 则显式拒绝；目录缺失的 unsupported kind 跳过。

返回的 vector 按原遍历顺序只包含实际对象，不保留缺目录的 ordinal slot。每次追加实际 item 都将 `BatchList.focus` 设为其新零基位置，所以非空列表最终 `focus = items.size() - 1`；空列表保留载入值或默认-1。

Input 先读 common、SourceKind、两项 focus、两项 focus-top 和 ADFFlag，再读 file/folder 路径。两组循环共享同一个字符串：字段缺失时保留最近成功值，file 到 folder 的切换也不清空；成功读取单空格会清空它。追加路径将该组 focus 设为追加索引，空组保留读入值；focus-top 不变。例如 FileCount2 只提供 FilePath1=A，FolderCount2 只提供 FolderPath2=B，结果 files为[A,A]、folders为[A,B]，两项 focus 都为1。

Input/Output common 默认 selected1、focused0、show-dialog0、own-setting1、make-adjust0，18组 layer-rule 全零。Show-dialog 仅对精确存储值1载入为1。Input 缺 SourceKind 时，list kind0 使用3，其余使用2。BFIL 使用其专用构造默认、动态行载入和补七行规则。

Output 确定默认值为 SourceKind2、DivideFlag0、WaitTime0、extension为cel、cut-folder为空；list kind1/2/3/5 的 WARN 为1，其余为0。`NativeBatchSetDefaults` 填充缺失的机器字段，已有 wire 字段覆盖它们。`load_native_batch_set_preferences` 投影存储字段，独立环境接口通过显式 host 输入执行文件系统规范化。

数值、字符串、BFIL 和通用操作查询共用累计工作量计数。宿主的 `string_value` 重载在正常返回和异常退出时都更新计数。声明计数、投影字符串、文件和元数据按各自字段与容器的表示范围检查。缺少对应目录时跳过该列表，实际存在的项目仍须校验类型。声明范围外的孤立文件不参与载入。参见[资源计量](resource-accounting-contract.zh.md)。

通用item字段遵循[operation合同](batch-operation-contract.zh.md)，包括有序精确宽度、未激活ToneCurve点与可变列。OwnSetting0在载入时一次解析对应全局Filter owner；缺失全局owner时显式保留constructor状态。Native保存通过逐叶Close写出解析后的typed item，raw archive transport保留原始leaf。

## Output 环境

```cpp
NativeBatchSetResolved load_native_batch_set_environment(
    const std::filesystem::path& preference_root,
    const NativeBatchSetEnvironment& environment,
    const NativeBatchSetDefaults& defaults = {}, std::stop_token stop = {});
```

environment 提供 host Documents 路径与 MNG catalog 选项。缺失 wire Path 先变为空，再对空/不存在路径回退 Documents，不扫描该回退。已有文件/目录路径不受 SourceKind/DivideFlag 限制，执行扫描；非空 catalog 用首 basename 覆盖 CutFolderName，空 catalog 保留名称。结果拥有规范化偏好及各 Output 的 runtime catalog；provider 回调前冻结选项、defaults 与根路径。已有目录在扫描前执行 BatchSet 路径准入，拒绝调用方提供的 symlink/reparse 祖先，早于任何 CF06 创建；macOS 受保护的 `/tmp`、`/var` 别名仍可用。已有普通文件仍返回空 catalog。[MNG catalog 所有权及依据](mng-catalog-contract.zh.md) 定义发现、排序、CF06 副作用、上限及现代失败策略。

## 保存与失败

保存要求显式 OpenFolder 和每个实际 Output 的全部 optional 字段，所以 Output 在41个 common 记录后完整输出10个 subtype 字段。机器状态未解析时在写文件系统前拒绝；显式空串合法，写成 native 单空格 sentinel。调用者提供的缺失 list/item slot 不写 kind 和子节点，但声明 count 仍为 vector 长度，对应带空指针检查的保存遍历；native 载入的实际集合保存时会压缩为连续一基编号。

写入者先验证完整 typed plan、字符串宽度、count、kind/value 和汇总限额，再打开目录。随后通过 NativePreferenceHost 打开 root、list、item；每个 item 先于其 list Close，各 list 先于 root Close。Root pending 顺序为 count、逐个 list kind、OpenFolder；list 为 item count、name、focus、逐个 item kind，各 subtype 保持其原版字段顺序。

每次 Close 合并目标当前旧记录后原子替换一个文件，不复制其他输入根中的未知记录。未遮蔽目标 label 经 native 转换，旧零/非正 payload count 或空 label 停止扫描。旧高编号目录和无关文件不删除。后续 Close 或取消失败会保留先前已关闭的子节点，并保留失败节点的原文件；这是逐叶发布，不是整树事务。显式错误向上传播，不复现原版吞异常或非法 factory 指针访问。

文本沿 host 的 C-prefix、所选代码页、CR 转换和空串规则。OpenFolder、Input file/folder 路径、Output Path 另按已恢复的 RCFilePath::GetFullPath 处理：读取保持原文本，保存删除普通非根路径的尾反斜杠，保留单反斜杠根和 `C:\` 这类 ASCII drive root。正斜杠、大小写、点组件不变。Native double-byte probe 保护 trail5C：CP932 `83 5C` 原样保留，`83 5C 5C` 只删除末尾独立分隔符。CutFolderName 是普通字符串，保留尾反斜杠。官方文档中的非根 `\\server\` 删除其尾分隔符。Legacy PathIsRootA 对带尾分隔符的 UNC share/device 及重复 UNC 分隔符分类未闭合，因此明确拒绝这些变体；不带尾分隔符的普通 UNC 原样通过。根示例来自 [PathIsRootA 官方源码](https://github.com/MicrosoftDocs/sdk-api/blob/docs/sdk-api-src/content/shlwapi/nf-shlwapi-pathisroota.md)，新版 PathCch 是不同 API。

## 生产 CLI

```sh
paintman_process - preferences-root batch-set-prefs-native \
  --batch-input frame.cel --name Fill --fill-family 1 \
  --fill-row ffff00000000ffff 20 30 1
paintman_process input-root output-root batch-set-copy-native
paintman_process preferences-root - batch-set-run-native --batch-list 0 \
  --batch-documents /path/to/Documents
paintman_process preferences-root - batch-set-resolve-native \
  --batch-documents /path/to/Documents
```

四个 native 命令接受 `--pref-code-page`，默认20127。CLI 配方文本/defaults 为 UTF8，在 native 保存前编码为 ACP；resolve JSON 将 raw 字段解码为 UTF8。`batch-files`、`batch-current`、`batch-sequence` 也可在 `--native` 下使用该选项；纯 archive 命令拒绝它。

创建接受 batch-set-prefs 的配方选项及 --batch-open-folder，产生一个kind6列表，依次为Input1、有序middle items和Output2。重复 `--batch-item KIND PFF|-` 可选择29个通用operation或BFIL23；不显式提供item时，既有BFIL选项创建BFIL23。`--batch-source 0..3` 选择存储的输入source，folder参数要求Source1。CLI 为新配方显式选择：未设的输出名称/路径为空，number和number-kind为零，WARN为零，extension为cel、cut-folder为空，OpenFolder默认空串。这些是新配方的选择，不是恢复的机器默认值。可选 raw --prefs 片段提供 typed BFIL 值，只有这些 typed 字段进入 native writer。通用item使用其自己的PFF参数。

复制载入 native 集合并保存到全局偏好根，可写入已有目标或同根。--batch-open-folder、--batch-output、--batch-prefix、--batch-number、--batch-number-kind 仅填充缺失机器字段，不覆盖已有 wire 值；必要状态仍缺失则写前拒绝。Run 先执行完整环境载入，再将规范化集合交给codec registry文件runner。任一 Output 需要 Documents 回退时必须提供 `--batch-documents`，Output2 也适用。Run 接受 `--cf6-image-extension` 及 OpenFolder/LayerName/Number/NumberKind 默认值，按压缩后的 list 索引与最后实际存在的 Output item 索引选择 catalog。[Catalog 执行合同](batch-set-catalog-contract.zh.md) 定义路由冻结、Divide、发布与失败边界。

Resolve 使用显式环境接口载入。输出 `-` 时以 JSON 报告规范化字段及 catalog；目录输出通过逐叶 Close 保存规范化偏好集合。可选 OpenFolder/LayerName/Number/NumberKind 默认值用于解析保存所需字段。catalog 载入可在偏好保存验证失败前创建或关闭 CF06 文件。Copy 使用字段投影入口；run 与 resolve 使用环境载入，catalog 副作用可早于文件执行准入失败。

## 依据与检查

PaintMan 6.6.0.0 已保存 x86 依据包括 root载入/保存6AE680/6AE890、list载入/保存6AE280/6AE420、Input载入/保存6BFAD0/6BFCF0、路径追加6BEDE0、list追加6ACE60、Output载入/保存6C1910/6C0380。Root/list发布顺序见PaintMan Win32 的载入和保存流程；Input字符串复用与focus见1163595–1163783及1162271–1162286。列表载入逻辑位于 `6AE357–6AE39B`。rcwCmn 负责路径尾部分隔符的删除和旧式根目录检查。

paintman_native_batch_set_preferences_contracts 检查独立BE字面量、native/archive投影差异、稀疏目录压缩、字符串继承/focus、目标Close合并、subtype顺序、必要状态、工作量、取消及部分发布，并调用真实CLI创建/复制/重开树，执行BFIL至实际raster修改和CEL保存重开。paintman_cut_folder_contracts 检查环境规范化、真实catalog/CF06载入、callback快照及规范化native CLI保存。未验证原版执行、Windows、UI、鼠标或实体笔。locale 特定 catalog 排序、准入operation以外的全局owner与完整机器默认解析仍开放。通用operation及sequence检查见[operation合同](batch-operation-contract.zh.md)和[sequence合同](sequence-playback-contract.zh.md)。`paintman_batch_set_catalog_contracts` 通过 core 和生产 CLI 检查 catalog 路由保存、Divide、压缩 Output 关联及回调生命周期。

`paintman_batch_locale_contracts` 覆盖 CP932/936 路径字段及逐叶 Close、独立 DBCS 分隔符字面量、Source0/1 × Output0/1/2、Source2 catalog 转发、编码冻结、MNG/CF06 刷新、Documents 回退、外来路径拒绝及真实 native CLI raster 输出。验证为静态重建与本地 headless 检查。
