# CutFolder 持久子目录

英文权威：[Persistent CutFolder children](../cut-folder-children-contract.md)。

```cpp
struct CutFolderChildView {
    const std::filesystem::path& path;
    std::uint16_t flags;
    const CelFolder& owner;
};
void CutFolderRoot::expand_children(std::uint32_t mask = 0,
    const MngCatalogOptions& options = {}, std::stop_token stop = {});
void CutFolderRoot::expand_children(std::uint32_t mask,
    const MngCatalogOptions&, CelFolderBudget&, std::stop_token stop = {});
std::size_t CutFolderRoot::child_count(std::uint32_t mask = 0) const;
std::vector<CutFolderChildView> CutFolderRoot::child_folders(
    std::uint32_t mask = 0) const;
const std::vector<MngFolderFailure>& CutFolderRoot::child_failures() const;
void CutFolderRoot::clear_children(std::uint32_t mask = 0,
    std::stop_token stop = {});
```

根拥有四组在 heap 上分配的 child owner，每个 child 持有获准目录拼写、flags 和一个 [CelFolder](cel-folder-contract.zh.md)。展开协调目录成员，保留已有 owner 及其待写 CF06 状态。[根加载](cut-folder-root-load-contract.zh.md)与创建保持这些组为空，直到显式展开。

`child_count()` 汇总选中组的长度，无分配；`child_folders()` 返回自有 vector，元素为借用的 const view。引用的 path 和 CelFolder 在排序、追加和根移动后地址稳定；prune、clear、成功 Close、析构或覆盖 owning root 可令其失效。调用方维持 owner 生命周期，并同步根、budget 和文件系统访问。C++ consumer 使用匹配的 header 与 library build。

## 分组与发现

Kind1 仅用 mask 低16位：为零全选，否则只检查 bits1/2/4/8。因此 `0x10000` 全选，`0x100` 和 `0x10` 均不选组。View 按 Layout、Key Animation、Inbetween、BG 顺序展平选中组。

| 组 | Mask bit | 发现的目录 | Initial flags |
| --- | --- | --- | --- |
| Layout | 1 | 精确直属 `Layout` | `0x1001` |
| Key Animation | 4 | 精确 `Key Animation` 内的直接可见目录 | `0x1004` |
| Inbetween | 8 | 精确 `Inbetween` 内的直接可见目录 | `0x1008` |
| BG | 2 | 精确直属 `BG` | `0x1002` |

角色名比较区分大小写。Layout/BG 即使含目录也直接打开自身；animation container 打开其子目录，不打开自身。未选组保留成员。

Kind2 忽略 mask，仅使用 Inbetween 存储组。它枚举直接可见目录，排除精确 `-Key`；只要有任意可见 inner directory 就抑制 outer candidate，即使全部 inner Open 失败。Inner flags 为`0x2018`，没有 inner candidate 的 outer flags 为`0x2008`。最终 basename 精确为 `Layout`/`-LO` 时加 bit1，`BG`/`-BG` 时加 bit2；两种 root kind 均应用此规则。

其他 root kind 没有发现路径。根目录缺失时在 prune 前返回，保留 cache。Portable adapter 使用宿主 iterator 顺序，跳过直接 symlink 和隐藏目录，沿用已有 Windows/macOS/POSIX hidden 映射。可达 child basename 使用有界 ASCII profile。

## 成员与待写状态

展开先 prune 选中组中路径已不存在的 owner。仍存在的路径保留 owner，即使已经变成普通文件。现代实现先 Close 缺失 owner 再移除；Close 失败时保留该 owner 及后续未处理项供重试。

Candidate identity 限于同组。Portable adapter 对 generic host path 拼写执行 ASCII case folding 并移除尾部 host slash，保留拼写，不 canonicalize 文件身份或解析 Shell alias。原版 Win32 equality 删除尾部反斜杠并执行 narrow 不区分大小写比较；portable 转换显式映射宿主分隔符。

命中 candidate 复用首个 owner，保留 flags、index 和地址，不执行 Open、CF06 读取、目录刷新或 registry 重新分类。新增图片或外部 CF06 修改需要先 clear 对应 child 再展开才可见。因此 kind2 在 outer 后来出现 inner 时，可以同时保留仍存在的旧 outer owner 和新获准 inner owner。

新 candidate 调用 `CelFolder::open`，传入 image extensions 和共享 budget。缺失 CF06 在 Open 时发布；已有 CF06 刷新可以留下待写状态。普通 Open 错误跳过 child，追加 path/error 诊断，不启用 kind2 outer fallback。诊断 vector 表示最近一次实际进入的展开尝试；根缺失早退和显式 clear 保留它。

Root Save 只写根 metadata。Root Close 先保存 dirty 根 metadata，再按 Layout、Key Animation、Inbetween、BG 和组内当前顺序 Close child；kind2 仅 Close 一组。根 clean 或 primary MN6 只读均不阻止 child Close，各 CF06 独立处理只读。Child 成功 Close 后才移除；失败时已完成移除保持完成，失败和后续 owner 保留，全部成功后 root 才变为 closed。显式 clear 对选中组采用相同 child 顺序和重试规则。析构及 move assignment 均不隐式 I/O。

## 排序与错误边界

Kind1 展开成功后排序全部四组，即使 mask 没有选组；kind2 排序其一组。精确 reserved basename 依次为 Layout/`-LO`、BG/`-BG`、Key Animation/`-Key`、Inbetween，其他名字随后。同 rank 时，`MngCatalogOptions::compare_paths` 返回整数则采用它；`nullopt` 或未提供 provider 时使用 ASCII basename 不区分大小写比较。Provider 必须维持一致 strict weak order，并保持文件和根状态。

排序使用私有 owned key，单组成功后才发布 permutation。失败组保留原序，之前已排好的组保留已发布顺序，heap owner 身份稳定。Child operation 期间，重入 expand、clear、Save、metadata edit、Close 和 child-view snapshot 均拒绝；比较 provider 移动根会在发布前被检测，展开栈期间私有 key 仍有效。活动 member call 中销毁对象、未同步并发访问不在调用方生命周期合同内。

| 失败位置 | Cache 影响 |
| --- | --- |
| Settings/snapshot 准备 | 保留已有 cache |
| Prune | 已完成移除保留，失败与后续 owner 保留 |
| 普通新 child Open | 跳过该项，追加诊断 |
| 普通目录枚举/准备 | 显式 Close/clear 选中组后重抛，保留未选组 |
| 排序 | 失败组 cache/原序保留，之前已排组保留 |
| 取消、allocation failure、资源上限 | 保留有效获准 owner，已完成文件副作用和移除保留 |

枚举清理本身可以在 Close 时失败，此时保留未完成 owner 并传播失败。显式重试避免原版析构在异常展开中再次写入，是现代安全策略。原版 EH 也区分枚举、prune 和排序，不能用覆盖整次 expand 的统一清组 catch 替代。

## 边界与 CLI

一次展开与各次新建的 CelFolder Open 共用工作量和内存计数。查找比较、目录访问、选项和排序键都计入总量。传入 `CelFolderBudget&` 可跨展开累计，默认调用从零开始。计数独立于实际常驻内存。裁剪和清理采用线性压缩，包括失败路径。参见[资源计量](resource-accounting-contract.zh.md)。

子项和访问次数使用原生有符号计数范围。主机路径拒绝内嵌 NUL，实际访问的基本名称拒绝分隔符、控制字符和 `.`、`..`。资源错误和取消传播至调用方。精确的 Windows Shell 比较需要对应的提供方。

```sh
paintman_process /work/CUT/cut.mn6 - cut-root-children \
  --model-root 'C:\CUT' --cf6-image-extension tga \
  --root-child-mask 4 --root-child-mask 4 \
  --root-child-clear-mask 4 --root-child-mask 4 \
  --mn6-label-hex 4c4f --mn6-label-hex 4b4559 --mn6-label-hex 494e42 \
  --mn6-label-hex 53504543 --mn6-label-hex 5041494e54 --mn6-label-hex 4658 \
  --mn6-label-hex 4247 --mn6-label-hex 434845434b --mn6-label-hex 43414d
```

`cut-root-children` 接受 root-load settings，要求 output `-`；只 load 一次，按参数顺序执行两种 action flag，最后显式 Close。没有 action 时展开 mask0。重复展开保留 child owner，clear 先 flush/remove 选中 owner，后续展开重新打开。Root load/model-thumbnail 副作用仍适用。每个 stage 输出完整当前 child view、flags、pending 状态、fields70/74、entries 和最近展开诊断。仅在最终 Close 成功后输出 JSON；后续失败保留之前文件副作用。

命令行检查目录访问数、条目访问数与 JSON 估算长度是否溢出。动作参数只对本命令有效，排序使用可移植的 ASCII 回退。[根引用管理器](cut-folder-root-manager-contract.zh.md)、目录表输出和系统 Shell 提供方各有独立入口。

## 静态依据

PaintMan6.6.0.0 x86 保存 ASM `4CD890`（333800–334465）给出展开与选组；`4CAC80`（329222–329317）给出复用；`4CAD60`（329317–329423）给出存在性 prune；`4CD740/4CCE40` 给出 flags 和 Open 结果。EH TryBlockMap2981869–2981875覆盖枚举 states2–8/10–15，清理由 `4C9CF0`（327669–327777）执行。Root Save `4C9A00` 只写 metadata；root 析构 `4CB4D0` 和 child 析构 `4CCD00` 给出写入顺序。`4C8960→4C6060→4A7950` 给出 private-copy 排序、reserved rank、Shell 比较和 narrow fallback；rcwCmn ASM60180–60240及59080–59158给出 native path equality。

`paintman_cut_folder_root_children_contracts` 检查独立 role/mask/flag 字面量、稳定身份与不重扫、错误层级、写入顺序/重试、共享准入、取消、排序/provider 重入、移动和实际 headless CLI 发布。原版静态依据和重建测试不建立原版执行、Windows、UI、鼠标或真实数位笔行为。
