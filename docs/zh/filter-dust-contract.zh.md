# 普通 Dust Core 合同

本文是[英文权威合同](../filter-dust-contract.md)的阅读译本。普通 `FILTER_DUST` 在 canonical 1/2/8/16/24/32/64 位 offscreen 上执行有序扫描线 worker。发现分量、物理块读取、报告矩形、选区清理及邻色投票都会影响输出。[活动 DUST 范围工具](../filter-dust-tool-contract.md)使用同一 worker 和独立 adapter。

## 接口与所有权

```cpp
FilterResult apply_filter(Raster&, FilterKind, const FilterSettings&,
    const FilterExecutionOptions&, std::stop_token = {});
FilterResult apply_filter_region(Raster&, FilterKind, const FilterSettings&,
    Rect target_bounds, const FilterExecutionOptions& = {},
    std::stop_token = {}, const std::optional<RasterSelection>& = {});
FilterResult apply_filter_region(DocumentData&, FilterKind,
    const FilterSettings&, const std::optional<Rect>& document_bounds,
    std::stop_token = {}, const std::optional<RasterSelection>& = {});

bool can_apply_dust_filter(const DocumentData&);
enum class DustFilterStatus : int {
    Rejected = -1, Cancelled = 0, Skipped = 1, WorkerFailed = 2, Applied = 0x4c3
};
struct DustFilterResult {
    DustFilterStatus status{DustFilterStatus::Skipped};
    std::size_t changed_pixels{};
    bool storage_changed{};
    std::string error;
    bool applied() const;
    bool cancelled() const;
    bool rejected() const;
};
// Member of Document; executes without a cached preview.
DustFilterResult apply_dust_filter(const DustSettings&, std::stop_token = {},
    const std::string& label = "Dust");
// Other Document members; DustFilterPreview is defined in retas/filters.hpp.
DustFilterPreview capture_dust_filter_preview(std::stop_token = {}) const;
DustFilterResult commit_dust_filter_preview(DustFilterPreview&,
    std::stop_token = {}, const std::string& label = "Dust");
// Public members of DustFilterPreview; private storage is omitted.
DustFilterResult run(const DustSettings&, bool cached_preview = true,
    std::stop_token = {});
bool ready() const noexcept;
```

传入 `FilterKind::Dust` 与 `DustSettings`。Raster bounds 和 coverage 使用目标局部坐标。Document bounds 减去 owner 原点；子 plane Common 原点不增加平移。整幅调用使用完整 offscreen。选区状态对应的 carrier 矩形由调用方另行提供，见[选区合同](../filter-selection-contract.md)。

每次调用准备私有 COW 候选。取消、非法输入、分配失败或累计资源耗尽保留完整输入。`DocumentData` 调用一起发布全部消费目标；每个成功消费的 plane 都设置 payload dirty，包括保留全部字节及 backing 的成功扫描。原始字节、物理 padding 及未触碰 backing 指针继续共享。

`DocumentData` adapter 保留既有目标策略：当前 mode4 仅选当前 plane，否则消费可见且已解码的 raster siblings。主族 mode4 Dust 拒绝。特殊 plane family `12100001` 使用首个 `11110002` sibling；首个匹配项隐藏时不使用 companion，也不继续找后续项。其初始不透明 cache 按相同像素坐标和白键透明谓词生成。带选区执行要求文档、owner、plane Common 与 offscreen DPI 相等。不带选区允许 owner DPI 不同；各目标要求 plane Common 与 offscreen DPI 相同。

## 普通 Document driver 与 history

`Document::apply_dust_filter` 拥有已 settle 的操作、选区 carrier 与 typed ROI history，直接读取 `Document::region_selection`。Query 与执行门控相互独立。其他 modal 所有权或浮动内容会在 binding 之前拒绝。

Query 要求当前 owner 可见，并至少存在一个 marked、可见且可操作的子 plane。它不要求 owner marked 或可操作，也不按 busy 字段门控。族 `10000100/10000400/11000800/11001000/18004000` 要求当前子 plane 的 mode 不为4；`10008000/12000200/14002000` 也允许 mode4。Query 不验证 backing。Binding 或 worker 实际消费的位置必须是已解码的 canonical raster storage，且 plane Common/offscreen 元数据与 DPI 相符。

运行任何 worker 之前，操作为全部子 plane 准备 binding，包括隐藏、未 marked 和不可操作的子项。State0 绑定各子项完整页面。State1..4 将已存选区 bounds 加上 `selectionOrigin-ownerOrigin`，按 `child0DPI/ownerDPI` 分别缩放并截断四条边，再与 child0 实际页面求交。交集为空时跳过全部 binding。否则，各子项接收同一个矩形，再裁剪到自己的页面；即使某个子项交集为空，也拥有 binding 和 dirty latch。

执行要求 owner marked、可见且可操作。当前 mode4 子项在可见时单独执行，包括未 marked 的当前子项。其他 mode 按存储顺序执行 marked 且可见的子项。执行忽略子项的 busy 和 operable 字段；Query 可以由另一个子项满足。

各 worker 独立地将输入 bounds 加上 `selectionOrigin-ownerOrigin`，按自己的 `planeDPI/ownerDPI` 映射。State0 使用实际 carrier 矩形，state1..4 使用已存选区 bounds。子 plane Common 原点不增加平移。各 worker 的窗口可以不同于公共 history 窗口。仅 state3/4 执行 mask cleanup，使用 `request_scale=ownerDPI/planeDPI`、`cell_scale=planeDPI/carrierDPI` 和 `offset=ownerOrigin-selectionOrigin`。显式 carrier DPI 独立于文档 DPI；尚未物化的 carrier 从文档派生初始尺寸与 DPI。

|Driver 状态|发布与 history|
|---|---|
|`Skipped` /1|保留 prebinding dirtiness；保留两个 history 方向|
|`WorkerFailed` /2|在首个映射后 ROI 为空的 worker 停止；保留已完成 worker 的写入/backing 及全部 prebinding dirty latch；保留两个 history 方向|
|`Applied` /1219|记录一个 typed item，包括未进行 binding 时的空 item；清空 Redo|
|`Cancelled` /0 或 `Rejected` /-1|丢弃完整私有候选，包括此前 worker 写入及 binding latch|

非空 worker 正常结束即算成功，即使没有源 piece、存储变化、像素变化或分量 damage。`changed_pixels` 统计已完成 worker 的实际样本差异，`storage_changed` 报告 worker 物化。正常 `WorkerFailed` 独立于非法输入、分配拒绝、资源耗尽和取消；这些异常路径采用重建程序的原子策略。

Typed Undo/Redo 仅复制各 binding 保存的 ROI，惰性捕获反方向，并解析原始 owner/plane 身份。它保留范围外像素/backing 及后续选区、可见性和 marks。七种位深都遵循[raw-copy 规则](../filter-dust-tool-contract.md#raw-roi-copies)。Bind 和 replay 锁存 live `raster_modified`；Save 将其清除。普通 native history 不改变通用内容 revision token，因此空 item 可以与成功但未绑定的写入共存，同时文档仍为 clean。Undo 该空 item 保留这次写入。每次接受的发布都递增 `state_generation`，包括无 history 和空 history 结果，因此达到 history 上限后重复的内容 token 仍能使旧操作失效。

MainWindow 非交互 Dust repeat 入口使用此 Document 操作。仅 `Applied` 更新 repeat 状态并刷新文档视图；正常1/2结果保留原版不通知文档的行为，即使已经发布 backing 或像素。交互接受使用下述准备操作。

操作在源冻结、全部 worker 目标、binding 快照和 history 准备之间共同核算存储和工作量。它预先记账两次物理选区 witness 扫描，并逐行检查取消。发布前，源字节、元数据、身份、选区 generation、modal 所有权及 history 状态仍须匹配。全部分配和 history 容量准备都在最后一次检查之前完成。末尾重入保留较新的编辑，并拒绝旧候选。

## 准备预览与接受

`capture_dust_filter_preview` 冻结已准入 owner、子项布局、完整源字节及实际选区 carrier。Document 必须比 capture 活得更久。Opaque token 独立保留原始 baseline。成功取得 token 占用的 `run` 冻结参数 packet，使此前结果失效，并从 baseline 开始。该工作中的取消或拒绝使 token 变为未就绪，live Document 保持不变。占用/重入拒绝保留正在使用的准备结果。

`cached_preview=true` 时，runner 执行 marked driver，不做 prebinding。正常 `Skipped` 和 `WorkerFailed` 仍生成 ready token；后续 worker 失败会保留此前的私有写入。接受跳过 driver、返回 `Applied` 并清空 Redo，即使准备阶段状态为1/2或没有字节变化。它考虑每个带 raster bit `10000000` 的子项，独立于 marks、可见性、operability 和 mode。非 raster 子项保留记录与 dirty 状态。

Cached history 按各子项自己的 DPI 独立映射已存选区矩形。State0 绑定该子项完整页面；state1..4 使用与其 worker 相同的边映射，再裁剪到该子项实际页面。选区交集为空时，跳过整个 binding 及其 dirty latch。各 primary 从捕获的 baseline 按相同 raw 坐标复制，不再做 DPI 重采样或原点平移。全部 binding 跳过时仍生成空 history item，文档可以保持 clean。Typed replay 与 native dirty latch 遵循上述普通操作。

`cached_preview=false` 时，准备阶段执行普通 prebinding driver，接受保留其结果策略：正常1/2发布 binding dirtiness 及已完成写入，不新增 item；`Applied` 记录 history。该模式对应关闭预览后的 Apply，不消费此前 cached candidate。

Token 属于一个 Document，全部别名只能消费一次。调用须串行：worker join 后才能读取 `ready()` 或接受。占用 guard 在替换准备存储之前拒绝同线程 `run`/accept 重入。接受先准备全部容量与 baseline ROI 快照，检查深层源字节、身份、generation、选区及竞争所有权，再仅发布准备的 raster 槽。未触碰的捕获 tile 恢复其匹配的 live COW 指针。分配拒绝或 stop 保留 live Document，并允许重试 ready token。共享资源上限包含 capture、一次 run 和接受；三次物理选区 witness 扫描都在克隆 mask 前记账。

FilterDialog 的完整分辨率接受 worker 使用此 token。其现有预览 checkbox 选择 cached 或 uncached 准备。Setup 在正常状态1或1219保存设置，仅在1219更新 repeat，全部正常结果都刷新文档视图。采样视觉预览保留独立 Raster 路径。重建程序在接受前保持预览像素私有；Cancel 丢弃 token，保留 Document 当前字节、padding、backing、dirty 状态、history 和设置。

静态原版将预览像素写入 live offscreen，每次重跑前从 baseline 恢复全部 raster 子项。其 `+40` 数组保存预览前 baseline，不是滤后输出；cached 接受从这些 baseline 建立 history，并保留 live 预览。重建程序用私有候选实现该最终发布。原版在 Apply 时读取 live 选区；重建程序的 stale guard 要求捕获的选区及 generation 保持不变。原版 suppressed-run 预览 profile 和任意外部 baseline override 不属于此 token 合同。

静态预览路径为 baseline 初始化 `6577A0`、reset `657920`、run `653250`，以及 cached 接受 `657700 -> 6540D0 -> 449570 -> 44C4E0`。Cancel 经 `6E24A0 -> 6531F0` 恢复初始参数和 raster baseline。这些路径确定 baseline 的复制方向及逐子项 history 窗口；私有 token 是重建程序的所有权机制。

## 参数与 typed 谓词

像素尺寸截断 `binary64(binary64(double(size_px) / owner_dpi) * plane_dpi)`。Raster 调用的两种 DPI 都取自身 DPI。毫米尺寸为 `rtDouble2Int(binary64(binary64(size_mm * plane_dpi) * reciprocal25_4))`，其中 `reciprocal25_4 = 0x1.42850a142850ap-5`。换算尺寸保留重建程序的 0..20,000 饱和策略，包括正向溢出。换算为零仍执行分量发现及块读取。

|深度|普通模式透明样本|白键 mode5 透明样本|
|---|---|---|
|1 / 8|raw 零|raw 零|
|2|raw 零|除3以外的全部 code|
|16|alpha 字节零|alpha 字节零|
|24|已有 backing 的样本均不透明|精确白 BGR|
|32 / 64|alpha 零|alpha 零或精确白 RGB|

Opaque 清除不透明分量。Transparent 填充透明分量。深度大于1时，两者在工作矩形内按已有源块生成初始 1-bit 不透明 cache。泛洪读取可以给该 cache 增加零块，后续外层 piece 能看到更新后的物理块存在性。深度1直接读取原始 surface。

ExactColor 也直接读取原始 surface。相等 worker 仅有1、8、32、64位分支。RGBA 分支把两个 alpha 零样本视为相等，即使其隐藏 RGB 不同；Exact32 mode5 还把全部白 RGB 与 alpha 零样本合为同类。Exact64 将白色单独处理。2/16/24 位相等谓词恒为 false，因此合格 seed 可以泛洪整页，不能直接返回内容 no-op。

## 分量发现与物理存储

Worker 按 tile 行顺序扫描工作 piece，在 piece 内按行扫描样本。每个合格 seed 建立新的扫描线分量，LIFO 栈保存 span 与方向。部分 span 边界检查之前就会探测坐标，包括左扫描失败后的向右 lookahead。每个块第一次被探测时冻结其完整逻辑区域的相等谓词。

深度1及 ExactColor 的源读取使用写锁，在大小、严格内含及实际 mask 检查之前物化原图缺块。新存储在1/2/8/16位为 raw 零，24位为白 BGR，32/64位为透明白。已有字节与尾部 padding 保持不变。完全缺失的源没有合格初始 piece，继续保持缺失。

报告矩形保留原版 span 端点更新，可能不同于全部发现位的 tight extent，单行图像尤为明显。Worker 只把报告矩形内的位导出到物理分量 mask，再把该 mask OR 到全局 visited。Visited 抑制后续 seed，不限制后续泛洪。每次合格尝试最后都把写锁下的原图游标恢复到 seed，包括大小或内含检查拒绝的尝试。

报告的两个尺寸都必须不大于换算尺寸，各边必须严格位于工作矩形内部。随后 state3/4 coverage 清除物理 carrier 内被排除的分量点；carrier 外的点保留成员关系。Cleanup 在裁剪 carrier extent 之前，按映射 job 优化全零分量块；每个触及块都检查完整逻辑导出 mask。邻色投票与最终填充消费清理后的物理 mask。被排除的分量点可以成为替换色邻点。

邻色选择按行遍历保留的分量样本，依次检查 L、R、U、D。每条外部邻接边记一票。原图写锁也覆盖这些颜色读取，因此会物化缺块，包括没有保留分量点的块。最终填充只访问存在的分量块；非零 alpha payload 可以分配目标块，透明 payload 跳过缺失目标块。最终填充保留零目标 backing，不执行目标 Optimize。

特殊 companion 的外层行设置会重置其游标。投票把游标移到每个被测试的外部邻点，包括被 companion 谓词拒绝的邻点。原版尝试后的恢复错误地移动 visited surface，未恢复 companion，因此下一 seed 的门控可能读取遗留邻点游标。Worker 保留该行为，以及发现分量内部单独进行的实际 seed 复查。

## 邻色键与替换

Native key 为 `R | G<<8 | B<<16 | A<<24`，或按0/16/32/48位移的 WORD 通道；raster 物理字节仍为 BGR(A)。投票按 unsigned key 升序，等票保留首项。BYTE 选择要求 alpha 非零。WORD 选择却测试 key byte3，即绿色高字节，因此透明 WORD key 也能胜出。Cached Opaque/Transparent 即使处于 mode5 也保留白邻色 alpha；Exact32 mode5 在投票前清零白邻色 alpha。

Opaque 使用目标的 typed 默认色。有票但无合格 key 时使用相同默认色：1/2/8/16位零、24位白 BGR、32/64位透明白。完全无票则跳过填充。深度1的 Transparent 写1，ExactColor 反转 seed 位。Set32 用 `gray=(R+4*G+2*B)/7` 转换低位深颜色；2位使用 alpha128 与 gray127 阈值，8位写 `((255-gray)*(alpha+1))>>8`，16位写 `[alpha,gray]`，24位恰好写三个 BGR 字节。WORD 替换保留完整四个 WORD 通道。

`Applied` 表示非空裁剪 ROI 的 worker 正常结束，独立于像素变化、backing 变化和正分量 damage。因此，全缺失源、零尺寸扫描或 coverage 全零时，也可以返回 `Applied`，同时 changed 样本为零、backing 不变。空裁剪 ROI 返回 `Unchanged`；取消与拒绝保留独立状态。`changed_pixels` 统计最终 raw 样本差异，以及获得不透明白 backing 的 RGB24 逻辑样本。[Canonical CEL/DGA 保存](../native-storage-contract.md)单独优化空 coverage 块。Undo/Redo 保留保存前的完整字节与拓扑。

## 边界与证据

Canonical 元数据要求宽高为正且可转换为原始坐标、面积可表示、正有限 DPI、canonical 色序，以及精确尺寸且坐标有效的 tile backing。设置要求 mode0..2、有限毫米0..1,000、像素0..20,000。消费目标共同核算存储和工作量，包含源保留、五份带 guard 位图、块存在性表、扫描栈增长、投票节点、实际扫描、块初始化/克隆及最终比较。这些上限及原子发布属于现代策略。

位图读取对逻辑范围外的 lookahead 返回零 sentinel。原版 `5F68D0` 每行多分配一个 DWORD，但宽度模32等于31时，`width+1` 探测仍可能越过该行。重建保留有序的有效探测，并安全地为额外逻辑读取返回零。

选定静态原版为 PaintMan6.6.0.0 x86 和 rcwCmn6.5.8.0。PaintMan提供 `6618A0 -> 6614D0 -> 660F00`、cache builder `660330`、seed/分量门 `65FF20`、相等 `5F4970`、惰性 loader `5F7300`、扫描线 `5F7A70`、报告 mask 导出 `5F57D0`、selector `660580/660640/660700/660930` 和最终填充 `660B70 -> 5E7120`。rcwCmn提供 typed 谓词、RTCOLORREF getter/setter 与 clear 值。Wrapper `6614D0` 在映射范围与页面交集为空时返回 false；`660F00` 正常结束返回 true，`6618A0` 转发此 Boolean，独立于分量 damage。普通 query 为 `6552E0`，driver 为 `651960`，事务为 `6540D0 -> 449720 -> 44C4E0`；item 销毁释放快照，不执行 replay。`430A70` 广播文档通知，独立于 dirty counter。Kernel 保留已观察的操作顺序；这属于静态重建，不属于原版执行。

`tests/filter_dust_preview_contracts.cpp` 检查 cached 状态1/2接受、关闭预览后的普通发布、独立 mixed-DPI history 窗口、baseline reset、七种位深的无写入 history、隐藏 raster/非 raster 范围、backing 身份和物理尾部、分配/stop 拒绝、别名重入、参数冻结、stale 源及一次性所有权。`tests/filter_dust_document_contracts.cpp` 检查 query/driver 门控、七种位深的无写入 history、公共 ROI 与 worker ROI、正常失败时的部分发布、空且 clean 的 history、独立 carrier DPI、Save 及通用 history 交错、身份重排、分配/stop 拒绝、末尾重入、100项 history 上限和累计预算。`tests/filter_dust_contracts.cpp` 检查 typed raw 常量、key 排序、完整 WORD 隐藏 payload、零尺寸泛洪、全缺失源、成功但无写入的扫描及当前 Document 消费者的 history、对角 lookahead、单行报告 mask、仅邻居读取的分配、分量 Optimize、companion 游标保留、选区、COW、limits、取消/分配失败、Document 回滚、真实 history 与 CEL 重开。

```sh
cmake --build build/macos-arm64 --target paintman_filter_dust_preview_contracts paintman_filter_dust_document_contracts paintman_filter_dust_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_tool_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_dust_preview|filter_dust_document|filter_dust|filter|filter_selection|filter_tool|document_history|native_cel_interop)_contracts$'
```

采样视觉预览与 live 预览显示、`DocumentData` helper 的带选区 mixed-DPI 投影、Common/offscreen DPI 不一致的 transfer、自定义 clear 值及其他普通 filter kind 的 native 外层 driver 是独立能力。活动 DUST 工具共享这些扫描线/存储语义，并使用其独立的[ROI history 与存储/前置变化发布](../filter-dust-tool-contract.md#results-and-history-boundary)。原版运行像素、任意 x87 状态、其他版本、Windows、鼠标及真实数位笔验证未覆盖。
