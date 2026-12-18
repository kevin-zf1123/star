# 新建 CutFolder 根

英文权威：[New CutFolder roots](../cut-folder-root-contract.md)。

```cpp
std::string cut_folder_name(std::int32_t kind, const CutFolderNewMetadata&);
std::string cut_folder_layer_name(std::int32_t index);
CutFolderNewMetadata project_cut_folder_new_metadata(
    const Mn6RootInfo&, std::stop_token stop = {});
std::optional<CutFolderRoot> CutFolderRoot::create(
    const std::filesystem::path& parent, const CutFolderNewSettings&,
    std::stop_token stop = {});
void CutFolderRoot::set_metadata(const CutFolderNewMetadata&,
    std::stop_token stop = {});
void CutFolderRoot::save(std::stop_token stop = {});
void CutFolderRoot::close(std::stop_token stop = {});
```

该 owner 创建新 CutFolder 目录并发布 MN6 档案及 kind2 companion MNG。它持有路径和元数据，公开只读 archive view，允许替换元数据后执行 Save/Close。Owner 可移动，析构无 I/O；调用方负责同步，并显式关闭需要保存待处理修改的对象。Move assignment 丢弃接收方原状态而不保存；moved-from 对象的 Close 无操作。

## 创建与命名

`CutFolderNewSettings` 提供 kind、可选名字、name kind、metadata、九个资源标签和目录布局。`CutFolderNewMetadata` 的 paper/text 采用 [MN6 constructor 默认值](mn6-archive-contract.zh.md)；这是库默认值，不代表原版 GUI New 对话框的 settings owner。RootInfo `field_34` 保持 constructor 的24；创建复制提供的 `field_38`、`field_54`、paper name 和五个文本字段。

显式非空 name 跳过自动命名。空 name 时，`text_04` 为原样前缀 P，`text_10/text_1c/text_28` 为 M1/M2/M3。数字开头的字段解析十进制前缀，保留后缀，数值按最小宽度3/3/4补零；空字段按零处理；非数字开头则保留原文。全部输入取首 NUL 前缀；十进制溢出拒绝。

| Name kind | 名称 | P/M1/M2/M3 = Project/3/7/12 |
| --- | --- | --- |
| 0 | `C-M2-M3` | `C-007-0012` |
| 1 | `M2-M3` | `007-0012` |
| 2 | `M1-M2-M3` | `003-007-0012` |
| 3 | `P-M1-M2-M3` | `Project-003-007-0012` |

其他 name kind 返回空生成名称，创建会拒绝。补零只影响目录名称；保存的 metadata 保留原 C-prefix 文本。

创建目标为 `absolute(parent)/name`。任何已有目标（含普通文件及 symlink）直接返回 `nullopt`，不加载、不覆盖；该门控早于 metadata/layout 校验。新目标的 parent 必须是已有目录，直接 symlink parent 拒绝。创建先冻结 metadata、labels 和计划路径并校验，再建立根/子目录并立即 Save。后续失败只尝试递归删除本次刚创建的根，然后重抛；并发目录修改不在本所有权合同内，清理为 best effort，不是文件系统事务。

## 目录布局

令 N=`layer_count`，B 在 `omit_background` 非零时为1，否则0。名称对应恢复出的数值/布尔设置；B 改变循环界限，不改变起始标签。

kind2 的索引从0开始，条件为 `< N+1-B`。每个 label 始终建立 `root/label`；key 或 inbetween 任一个非零，再建 `root/label/label`；key 建 `root/label/label+`，inbetween 建 `root/label/label-`。最后固定建立 `root/-LO`。空 flag 数组视为全部0；非空数组必须覆盖整个索引域。

其他 kind 依次建立 `Layout`、`Key Animation`、`Inbetween`、`BG`，再对索引1至N−B，分别在两个 animation 目录建立 label。循环界限非正时只建立固定目录。创建不展开 CelFolder，也不写 `cfinfo.cf6`。

`cut_folder_layer_name(0)` 为 `-BG`；其余索引用无符号 `divmod(index-1,26)` 得 q/r，在 q 与 `byte(q+0x40)` 均非零时追加此前缀字节，再追加 `A+r`。因此26=Z、27=AA、702=ZZ、**703=[A**、729含反斜杠、4993=A。Helper 保留两字节算法；创建拒绝不安全组件，不把生成的分隔符解释为嵌套路径。

## 元数据与保存

Paper 赋值直接复制全部 scalar。每个 Length 始终复制 value；源 unit=`0xfffffffe` 时保留现 unit；源 reference DPI 仅在 ordered positive 时覆盖目标。零、负值、NaN 均保留目标 DPI；正无穷按该赋值规则接受。主 DPI 是独立 scalar，不参与之前 Length 的回退。

`project_cut_folder_new_metadata` 对 New 使用的 RootInfo 字段执行 native ASCII RCArchive 字符串读取，并在新 constructor 默认值上合并 Length；未知 suffix 丢弃。例如 `A CR B` 投影为 `A CR LF`，保留已恢复 reader 的边界行为。这是显式 raw metadata 投影，不绑定 model、不访问图片。

`CutFolderNewSettings::metadata_encoding` 指定六个 RootInfo 字节串的编码：paper name 和 `text_04/10/1c/28/48`。默认是 ASCII（码页20127）；GUI NewCut 显式使用 CP936。Owner 校验这些字节，并在元数据编辑、Save、Close 及移动后保留选定编码；MNG 文本使用相同字节。工序负责人、检查记录和模型说明沿用同一元数据编码。资源标签、生成的目录名和模型路径使用 ASCII。`project_cut_folder_new_metadata` 和 CLI 保留默认 ASCII 投影。新增 settings/member 字段改变 C++ 布局，消费者需要重新构建；MN6/MNG framing 保持不变。

`set_metadata` 先完整准备字段，再发布并标记 dirty；失败保留旧状态。Save 即使 clean 也执行。它先要求 MN6 目标为普通文件或新路径；已有 primary MN6 只读时，两文件均不写、清 dirty，并设置 `write_suppressed`。底层文件条件改变后，再次显式 Save 可发布当前元数据。

正常 Save 序列化 version0100、已知 metadata、三组各三个 category labels 和一个640×480空铅笔组。文本使用 native C-prefix/CR 编码；无未知 suffix。MN6 原子替换完成后，kind2 再生成以下 MNG tags：

| Tag | 值 |
| --- | --- |
| 0 | 十进制 `0` |
| 1 / 2 | Paper Length4 / Length5，经 `GetAsPixel(mainDPI)` 换算 |
| 3 | 主 DPI 截断为 signed int32 |
| 4 | RootInfo `field_38` |
| 5 / 6 / 7 / 8 | `text_04` / `text_10` / `text_28` / `text_1c` |

Length0/1 是页面尺寸，不提供 tag1/2。Unit0 按 `value/referenceDPI*mainDPI`，reference 为0直接返回0；units1/2/3/5/6按原版厘米/毫米/英寸/点/四分之一毫米因子换算，再调用共享 binary64 `rtDouble2Int`；未知 unit 返回0。默认 paper 生成1280×960/144DPI 的 MNG，同时保留720×540页面。MNG 文本保留 runtime CR/LF，不执行 MN6 的换行编码。

逐文件原子替换属于现代发布策略。原版 MNG writer 先删旧文件再创建/逐tag写；本 owner 在准备或替换失败时保留旧 MNG。两文件之间没有事务：MNG 数值、目标或发布失败会保留已更新 MN6 和 owner 先前 dirty。成功 Save 清 dirty；Close 仅在根 dirty 时保存根 metadata，再关闭并移除[持久子目录](cut-folder-children-contract.zh.md)；失败可重试，成功后幂等，并拒绝后续 Save/metadata 修改。

## 限制与 CLI

可达文本使用最多 65,535 字节的 C 前缀，资源标签使用 ASCII。MNG 字符串须装入 255 字节的载荷，不安全的末尾 CR 会被拒绝。根目录及子目录名称不得包含分隔符、控制字符、Windows 保留标点或末尾点号和空格。目录、元数据文件及暂存文件名遵循文件系统限制。布局计数和 MNG 数值转换须符合有符号 32 位范围。预检、显式 Close 和安全路径检查属于复刻策略。x87 异常载荷和各系统的排序行为不在本契约内。

```sh
paintman_process - /existing/parent cut-root-create \
  --mn6-kind 2 --root-name CUT001 --root-layers 2 \
  --root-key 0 1 --root-inbetween 1 1 --root-field38 24 \
  --mn6-label-hex 4c4f --mn6-label-hex 4b4559 --mn6-label-hex 494e42 \
  --mn6-label-hex 53504543 --mn6-label-hex 5041494e54 --mn6-label-hex 4658 \
  --mn6-label-hex 4247 --mn6-label-hex 434845434b --mn6-label-hex 43414d
```

Input `-` 选择库 metadata 默认值；普通 CT06 输入只通过上述投影提供 New 使用的 RootInfo 字段，category/model/pencil 集合及 `field_34` 不进入新根状态。使用输入 kind，除非 `--mn6-kind` 覆盖。九个依序 `--mn6-label-hex` 提供资源标签；output 为已有 parent目录。缺少或空 `--root-name` 时，`--root-name-kind` 选择自动命名。`--root-omit-bg/--root-field38/--root-field54` 接受 signed int32；重复 key/inbetween action 设置 kind2 索引，同索引后值生效。JSON 报告 `created`，新根另带目录与两个元数据路径；已有目标报告 `created:false`。

## 依据与范围

保存的 PaintMan ASM `4CB810`（330425–330718）给出创建门控/复制/清理，`4C9FD0`（328049–328407）给出目录布局，`4C6CD0/4C5320` 给出名称格式化。`rtGetCelLayerName` 位于 rtwUtl ASM16519–16599；paper copy `41B9C0→41C5F0` 及 rcwCmn Length赋值73419–73445给出条件字段；`4C6570/4C9A00/4C6640` 给出只读与分步保存。`paintman_cut_folder_root_contracts` 覆盖独立命名/布局oracle、实际目录与MN6/MNG bytes、metadata投影、失败清理、dirty/只读/retry/move和实际CLI。

[Raw MN6 codec](mn6-archive-contract.zh.md)、[MNG catalog](mng-catalog-contract.zh.md)、[CelFolder API](cel-folder-contract.zh.md) 保留各自所有权。本合同描述新根创建；[已有根加载](cut-folder-root-load-contract.zh.md)在同一 owner 接入 MN6 优先准入、runtime 投影、portable model binding 和源图 thumbnail 自动发布。[模型路径 API](cut-folder-model-path-contract.zh.md)拥有引用算术，[缩略图后端](model-thumbnail-contract.zh.md)拥有资源读取与生成。[持久子目录](cut-folder-children-contract.zh.md)保留 CF06 owner，[根引用 manager](cut-folder-root-manager-contract.zh.md)共享加载的根直到最后 release。Catalog 执行及 runtime Shell/alias provider 属于独立能力。证据来自原版保存 ASM 和重建 headless 测试，不覆盖原版执行、Windows、UI、鼠标或真实数位笔。
