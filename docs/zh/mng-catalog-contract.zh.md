# MNG CutFolder catalog 与 Output 环境

英文权威：[MNG CutFolder catalogs and Output environment](../mng-catalog-contract.md)。

```cpp
#include "retas/cut_folder.hpp"
#include "retas/batch_set_archive.hpp"

// 以下签名位于 retas 命名空间。
MngCutFolder open_mng_cut_folder(
    const std::filesystem::path& management_file,
    const MngCatalogOptions& options = {}, std::stop_token stop = {});
MngOutputCatalog scan_mng_output_catalog(
    const std::filesystem::path& directory,
    const MngCatalogOptions& options = {}, std::stop_token stop = {});
NativeBatchSetResolved load_native_batch_set_environment(
    const std::filesystem::path& preference_root,
    const NativeBatchSetEnvironment&,
    const NativeBatchSetDefaults& defaults = {}, std::stop_token stop = {});
```

接口通过 `.mng` 发现 mode2 CutFolder 子目录，并应用 native BatchSet Output 载入时的路径规则。`MngCutFolder` 拥有已解码管理字段及 live [CelFolder](cel-folder-contract.zh.md) 子对象；`MngOutputCatalog` 拥有发现的路径和子目录拒绝诊断。`NativeBatchSetResolved` 拥有规范化偏好集合及各 Output 的 runtime catalog，以压缩后的 list/item 索引关联。调用同步执行，与其他目录写入者的协调由调用方负责。

## MNG 字段与目录准入

`decode_mng_cut_folder_info` 按 3、1、2、5、6、8、7、4 顺序读取 native 首匹配 tag。宽、高、DPI、rate 为有符号十进制前缀整数；四个窄字符文本字段保留对象偏移身份。[管理文件规则](management-file-contract.zh.md) 提供 C-prefix 查询与字节上限。tag0 和记录顺序不限，未用到的畸形尾部可保持不可达。typed 接口要求八个 tag 均存在、tag1–4 可转数字，显式拒绝原版未初始化局部值与旧缓冲内容复用的情况。

`open_mng_cut_folder` 绑定传入 MNG 及同 stem 的 `.mn6` companion 路径。它枚举 MNG 父目录中可见的直接子目录，排除精确、区分大小写的 `-Key`。对各 outer 目录，考虑可见 inner 目录；只要存在任何可见 inner，就抑制 outer 候选，即使全部 inner Open 失败。没有可见 inner 时，outer 自身为候选。因此只有隐藏 inner 时仍选择 outer。展开止于此深度，outer 内普通文件不改变选择。

Open 前将候选完整路径与本 MNG 已成功准入路径比较，ASCII 比较忽略大小写。重复路径跳过 Open 及文件副作用；失败候选不保留 identity。不同父路径的同 basename 保持独立。CF06 格式或文件系统错误记录到 `rejected_folders` 并继续，现代参数/资源错误与取消向上传播。

每个准入候选都打开真实 `cfinfo.cf6`，包括刷新已有元数据。缺失 CF06 在子对象 Open 中创建；已有 dirty CF06 等待 `MngCutFolder::close()`，它按排序后的顺序关闭子对象，后续子对象失败时可重试。析构与 move assignment 无隐式写入。异常保留已创建或已关闭的文件；已有子对象的待写变更只随其 owner 存活。

## 排序与 flags

每个 MNG 按以下精确、区分大小写的角色 rank 排序成功准入的子目录：

| Basename | Rank | 附加 flags |
| --- | --- | --- |
| `Layout`、`-LO` | -4 | `1` |
| `BG`、`-BG` | -3 | `2` |
| `Key Animation`、`-Key` | -2 | `0` |
| `Inbetween` | -1 | `0` |
| 其他 | 0 | `0` |

flags 还包含 outer 候选的 `0x2008` 或 inner 候选的 `0x2018`。同 rank 使用可选 `MngCatalogOptions::compare_paths` provider：返回值提供有符号比较，包含零；`nullopt` 使用下述已恢复 CRT fallback。使用字节回退时， `Z10` 先于 `Z2`。provider 须提供一致的严格弱序且不修改文件系统。操作拥有已验证的选项快照，包括回调；调用方在回调内替换或销毁原选项不会销毁活动快照。相等项保留发现顺序，这是现代确定性策略。

`scan_mng_output_catalog` 按 host 发现顺序处理可见直接 `.mng` 文件。每个临时 MNG 独立展开、排序、追加全部路径，再显式关闭子对象。不做全局排序或去重；同目录两个 MNG 可追加同一组路径两次。MNG 成功展开后即设置 `management_found`，零准入子目录也为 true。缺失扫描路径或已有普通文件产生空 catalog，结果保留扫描路径。

## 编码传播

`MngCatalogOptions::text_encoding` 默认 ASCII20127，随 options 快照冻结并传给每个 CF06 owner。MNG/子目录 basename 在进入 native 字段前由 Unicode host path 严格编码为 ACP；名称的单组件校验基于解码文本，避免误把 DBCS trail5C 当反斜杠。MN6 companion 按原生最后点号规则生成，包括 `.mng -> .mn6`。根路径、返回 catalog 及 callback 参数保持 Unicode host path。

在 Windows 上，未指定 `compare_paths` 时使用 Shell PIDL 比较。同优先级的目录若没有可用的 Shell 比较结果，则按编码单元排序。ASCII 字母折叠为小写，CP1252 高字节保留无符号值。CP932、936、949、950、1361 的双字节字符映射为大写后作为单个无符号值比较。Windows 使用 NLS，其他平台采用可往返编码字符的固定映射。末尾孤立 lead byte 终止比较键。同一根下相对路径的去重也使用该键。UTF-8 采用无符号字节顺序并折叠 ASCII，属于可移植策略。旧版 NLS 的逐版本等价性尚未验证。

Native BatchSet 的显式 encoding overload 将其策略用于 MNG/CF06，存储 Output Path 严格解码后检查存在性，Documents/首 basename 严格编码回模型。无效编码或未映射 Windows 路径拒绝，不进入 Documents 回退。`batch-set-resolve-native` 的 `--pref-code-page` 同时作用于载入、JSON 文本准备及保存；JSON 解码在首个偏好写入前完成。独立 `mng-catalog` CLI 也接受 `--pref-code-page`，默认20127，并将策略传给同一 MNG/CF06 链。

### CP1252 比较依据

选定的 rcwCmn6.5.8.0 binary 中，`__setmbcp_lk`（`105808BB`）对 `MaxCharSize<=1` 将 multibyte flag 置零（`10580908`/`10580A13`）。`__mbsicmp`（`1057CFF9`）随后转入 `_stricmp`（`10581284`）；其 locale handle 检查（`105812A0`）选择 C-locale 循环（`105859E0–10585A2C`），仅折叠 ASCII，并按无符号字节比较返回 -1/0/+1。静态 locale 指针 `105C80C4` 指向 LC_CTYPE handle 为零的 `105C8070`；检查到的引用均读取或比较该指针。这些二进制观察无需调用宿主 locale 即可确定 CP1252 分支。Microsoft 另有[C-locale 默认值及 `_stricmp` 依赖 LC_CTYPE 的说明](https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/stricmp-wcsicmp-mbsicmp-stricmp-l-wcsicmp-l-mbsicmp-l)。

因此 `Z` 在 `€` 前（7A<80），`€` 在 `Æ` 前（80<C6），`Æ2` 在 `æ1` 前（C6<E6）；Unicode 排序或 Unicode case folding 无法同时保留后两项决定。DBCS 分支改为以 flag0x200 调用 runtime NLS 映射 wrapper，不能由此 SBCS 循环证明；65001 也进入 multibyte 初始化分支，不继承 CP1252 规则；其 initializer 使用 flags1 请求 NLS 转换，忽略失败后消费未初始化的局部表，因此不推断 native UTF8 folding 保证，纯 ASCII 输入也不例外。

`paintman_batch_locale_contracts` 检查字节字面量、C-prefix、显式/nullopt/零值比较器优先级、保留 rank、真实 MNG CLI 排序、native Output 的 raw 首 basename 字段，以及实际保存到所选目录的 BatchSet 编号输出。静态重建与本地检查不构成原版或 Windows 执行验证。

## Native Output 环境

`NativeBatchSetEnvironment` 提供 Documents 目录和 catalog 选项。Documents 表示调用方的 `SHGetFolderPathA(CSIDL_PERSONAL, CURRENT)` 等效结果，含 host 重定向。loader 在调用 provider 前拥有偏好根路径、defaults 与 environment 的快照。独立 `load_native_batch_set_preferences` 保持字段投影及显式构造默认合同。

环境载入对每个 Output 使用已存 Path；字段缺失时使用空串，即使调用方提供构造 Path 默认值也一样。空或不存在路径变为 Documents，跳过对回退目录的 catalog 扫描。该分支要求非空绝对 Documents 路径，但不创建或检查该目录。已有路径不受 SourceKind/DivideFlag 限制，进入扫描；已有目录在扫描前执行共用的 BatchSet 路径准入：调用方提供的 symlink/reparse 祖先在创建 CF06 前拒绝，macOS 受保护的 `/tmp`、`/var` 别名仍准入。普通文件正常得到空 catalog。非空 catalog 的首路径以完整 basename（含扩展名）替换 CutFolderName；零项时保留载入名称。runtime catalog 的 flags 与路径存在返回状态中，不进入 PFF wire。

## CLI

```sh
paintman_process /path/to/output - mng-catalog --cf6-image-extension png --pref-code-page 932
paintman_process preferences-root - batch-set-resolve-native \
  --batch-documents /path/to/Documents
paintman_process preferences-root normalized-root batch-set-resolve-native \
  --batch-documents /path/to/Documents --batch-open-folder '' \
  --batch-prefix P --batch-number 1 --batch-number-kind 0
```

`mng-catalog` 要求输出 `-`，接受重复 `--cf6-image-extension`，提供显式 native 图片 registry 集合。JSON 报告 `management_found`、以 Unicode 宿主路径表示的有序 `folders` 和子目录拒绝数。`--pref-code-page` 选择 native basename/CF06 字符串策略。CLI 共用上述 Shell 与编码单元比较路径。扫描可以写 CF06 元数据。

`batch-set-resolve-native` 要求 `--batch-documents`，接受上述扩展名及 OpenFolder、LayerName、Number、NumberKind 默认值。输出 `-` 时以 JSON 报告规范化 Output 路径、CutFolderName 与 runtime catalog；目录输出通过 native 逐叶 Close 保存规范化集合，保存要求全部必要构造字段已解析。catalog 副作用发生在 load 中，早于偏好保存验证。即使后续文件 runner 会忽略 SourceKind2 的路径，载入时仍规范化它。

## 上限与依据

一次目录表加载累计文件读取、选项、元数据、排序、目录身份和 CF06 载入的消耗。`CelFolderBudget` 重载支持跨根累计，环境加载器在各 Output 目录表之间共用计数。路径和名称遵循 [CelFolder 规则](cel-folder-contract.zh.md)。发现阶段跳过新符号链接，直接指定 MNG 符号链接时拒绝。准入前、遍历条目期间和发布子项前均检查取消。

runtime loader 将 item 失败上抛给调用方；原版 list loader 可以丢弃失败的临时 item 并继续。MNG/CF06 元数据在 stream Open 前要求为普通文件，已有特殊 Close 目标在替换前拒绝。显式 Close、原子文件、相等项稳定顺序、发现子目录使用绝对路径、安全名称及资源上限是现代策略。Windows 在同 rank 目录之间使用 Shell PIDL 比较。[已有根加载](cut-folder-root-load-contract.zh.md)、[根创建](cut-folder-root-contract.zh.md)及 [BatchSet catalog 执行](batch-set-catalog-contract.zh.md)由各自 owner 和合同定义。`batch-set-run-native` 执行完整环境载入，并将匹配的 runtime catalog 交给文件 runner。Native Shell PIDL 比较、DBCS/NLS 映射和其余 locale case folding、插件异常路径、Windows 文件系统验证及并发目录变更仍在这些 catalog 检查之外。

保存的 PaintMan 6.6.0.0 x86 ASM 覆盖 MNG load `4CBAB0`（330781–330965）、展开 `4CD890`（333844–334075）、子 flags/Open `4CD740`（333676–333746）、局部 path lookup `4CAC80`（329259–329278）、排序 `4C8960/4C6060/4A7950`、catalog `6C1580`（1166433–1166765）、Output load `6C1910`（1166773–1166875）。rcwCmn Win32 确定 ASCII 路径相等（60180–60240）、字面 SetFullPath（59681–59721）、存在性（62292–62327）及 Documents（59730–59761）。`paintman_cut_folder_contracts` 使用独立 framing 的 MNG/PFF 字节、真实 CF06 文件、provider 生命周期用例，以及实际 CLI 创建/规范化/保存。这些检查证明重建 headless 行为及其与静态合同的对应；未运行原版、UI、鼠标、真实数位笔或 Windows 验证。
