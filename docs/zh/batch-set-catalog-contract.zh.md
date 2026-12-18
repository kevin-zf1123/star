# BatchSet catalog 路由与 Divide

英文权威：[BatchSet catalog routing and Divide](../batch-set-catalog-contract.md)。

[BatchSet 文件 runner](../batch-set-contract.md) 为一次执行解析一条输出路由。Source0 显式已注册图像文件与 Source1 递归文件夹输入均支持 Output0 编号保存、Output1 basename 镜像和 Output2 原位保存。配方保持不变，runtime 编号属于本次执行。

## Catalog 所有权与路由

```cpp
// retas::BatchSetRuntime 的 catalog 字段；省略其他执行字段。
retas::BatchSetRuntime runtime;
runtime.catalog_options.image_extensions = {"tga"};
runtime.output_catalog = retas::MngOutputCatalog{}; // 显式空快照

auto result = retas::execute_batch_set_files(set, list_index, runtime);
```

`output_catalog` 缺失时，对配置的 Output0/1 Path 执行一次 [MNG catalog 扫描](mng-catalog-contract.zh.md)。显式快照（包括空快照）跳过发现。runner 只读取 management-found flag 和有序 folder 路径；Output2 忽略这两个 runtime 字段。执行回调在 catalog 排序或元数据写入前冻结，scanner 拥有其选项及 comparator 快照。comparator 替换或销毁调用方 runtime 不会改变已冻结的执行回调。原始配方须保持存活；回调修改它时，执行在 CEL 发布前返回 stale。

runner 选择完整 basename 与 CutFolderName 相等的首条路径。比较按冻结代码页的 native `__mbscmp` 规则区分大小写并包含扩展名；重复 basename 保留 catalog 顺序。目录回退与编号前缀分别决定：

| Catalog 状态 | 有效目录 | Output0 前缀 |
| --- | --- | --- |
| `management_found=false` | 配置 Path | LayerName |
| flag 为 true，存在首个精确 basename 匹配 | 匹配 folder 路径 | CutFolderName |
| flag 为 true，catalog 为空或无匹配 | 配置 Path | CutFolderName |

缺失 CutFolderName 按空串读取。因此 flag 为 true 且 CutFolderName 为空时，即使没有匹配 folder，也会产生 `0007.cel`。解析后的 Output0 前缀可为空，其余遵循所选代码页可无损表示的可打印单组件规则。Output1 使用同一目录选择，但以输入 stem 和配置扩展名命名；LayerName、Number、NumberKind、Divide 均不影响它的文件名。Source1 额外保留输入相对父目录。Output2 使用当前输入路径和实际已注册codec身份。

Output 0 或 1 且 `management_found=true` 时，首个匹配前访问的路径须非空且不含 NUL。目录表检查记录数、编码字符串和累计查询工作量是否可表示。选定目录还须通过 BatchSet 的文件系统检查。执行器在调用文件回调前完成路径解析，随后修改目录表或新建 MNG 不会触发重扫。

## 编号与发布

Output0 要求 Number 和已解析前缀。Divide 为零时还要求 NumberKind。主号最少四位，负号在内最少五字符：`7 -> 0007`、`-7 -> -0007`。NumberKind 为零递增，其余值递减；当前主号超出 `[-9999,9999]` 时，下一主号为零。

Divide 非零时在扩展名前追加两位子号：主号 -7、前缀 Shot 产生 `Shot-0007_01.cel`。每次 `execute_batch_set_files` 从子号一开始，推进到 99 后回到一。Number 与 NumberKind 保持不变，NumberKind 可缺失。两项计数均跨有序 Source1 roots 延续；空 root 不耗号。Output1、Output2 均不推进计数。

runner 按既有独占输出策略预检目标：Source0一次，Source1在到达每个root时分别执行。Source1在前一root完成后重新发现下一root，按目录优先顺序遍历。同一固定主号的 100 文件 Divide run 会重复后缀 01，在首次 CEL 保存前拒绝。已有文件与大小写 alias 同样拒绝而不覆盖。逐次执行的计数器、逐root namespace准入和独占原子发布属于现代策略；原版可变 Output 对象在保存前推进，重复执行同一对象可延续子号。

Catalog setup 打开真实 CF06 子对象，在文件规划前关闭待写元数据。后续输入、命名、解码或保存失败保留这些 setup 副作用和已完成的图像文件。逐文件 CEL 保存不再次更新 CF06，也不写 MNG/MN6。CEL/DGA 输出使用 canonical 编码、请求的扩展名，并保留原文档深度、layers 和无关数据。Save 后取消保留该文件并停止下一项。

## Native 偏好与 CLI

`batch-set-run-native` 执行完整 [native environment load](native-batch-set-preferences-contract.zh.md)，对每个实际 Output 应用 Documents 回退与 catalog 规范化，Output2 也适用。非空 catalog 用首 basename 替换 CutFolderName。runner 按压缩后的 list/item 索引，选择当前 list 最后实际存在的 Output 所关联状态；中间 Output 与缺失物理目录不使关联错位。传入已解析快照避免第二次扫描。

环境载入在扫描已有目录前执行路径准入，在 CF06 写入前拒绝调用方提供的 symlink/reparse 祖先，macOS 受保护的 `/tmp`、`/var` 别名仍准入。缺失 Path 使用显式绝对 Documents 而不扫描它；已有普通文件产生空 catalog。loader 保留存储 Path 文本，发现过程使用准入后的 canonical 路径。路径检查要求目录由外部协调，不提供对并发祖先替换的事务保证。

```sh
paintman_process - recipe batch-set-prefs \
  --batch-input Take.cel --batch-output /path/to/output \
  --batch-prefix L --batch-number 7 --batch-divide 1 \
  --batch-cut-folder Shot
paintman_process recipe - batch-set-run --cf6-image-extension tga
paintman_process native-preferences - batch-set-run-native \
  --batch-documents /path/to/Documents --cf6-image-extension tga
```

创建接受 signed `--batch-divide` 和 `--batch-cut-folder` 文本。只有非零 Divide 可省略 NumberKind。显式文件输入带输出目录但不带编号组时选择 Output1。空前缀合法，字面单空格因 native PFF 的空串 sentinel 规则而拒绝。Native run 还接受 OpenFolder/LayerName/Number/NumberKind 默认值，已有 wire 值优先；任一 Output 需要回退时必须提供 Documents。Raw run 从存储 Path 发现，不执行该 native 规范化步骤。

## 静态依据与验证范围

保存的 PaintMan 6.6.0.0 x86 PaintMan 确定 `6C1350` 首匹配目录选择（1166234–1166304）、`6C06B0` 前缀选择（1164942–1164964）、Divide 格式（1165000–1165007、1165061–1165070）、子号初始化（1166010–1166015）及 `6C08A0` 推进（1165139–1165178）。`6BA9A0` 构造 Output1 并跳过推进（1155570–1155721），Source0、Source1 调用分别位于 1159214–1159226、1159860–1159871。Output load `6C1910` 调用 catalog `6C1580`，追加排序后 child 路径，再销毁各临时 root 并关闭 dirty CF06（1166573–1166648）。`RCString::operator==` 在 rcwCmn 12878–12917 调用 `__mbscmp`。

`paintman_batch_set_catalog_contracts` 检查字面输出名、精确匹配/回退、重复 basename 顺序、CEL/DGA 保存重开、空前缀、Divide 99/回绕、跨 root 计数、setup 元数据副作用、回调替换/销毁、配方编辑 stale、空输入的快照比较工作量准入、native 稀疏索引关联及真实 raw/native CLI。Core、archive、native-preference、CutFolder、CLI 专项覆盖相关周边行为。这些证明重建 headless 行为及其与静态证据的对应；未运行原版、Windows、UI/UX、鼠标或真实数位笔验证。UI设置、WARN 交互、native Shell PIDL 比较与完整 locale case folding仍由独立实现边界管理。

Source2使用live CEL sequence及同一解析后catalog路由；Source3遵循native休眠no-op分支。Current-document执行忽略Output。其history、callback与cleanup边界见[BatchSet合同](../batch-set-contract.md)和[sequence合同](sequence-playback-contract.zh.md)。

路径与命名消费使用 `BatchSetRuntime::text_encoding`，catalog host basename 严格编码为 ACP 后匹配，选中路径保留 Unicode 宿主身份。Source2 经文件 runner 分派时保留显式 catalog 和比较器。MNG 支持 CP1252 C-locale 字节 fallback；DBCS/UTF8 非 ASCII 同 rank 排序需要 provider，详见[编码合同](native-batch-set-preferences-contract.zh.md#显式编码与文件系统路径)。
