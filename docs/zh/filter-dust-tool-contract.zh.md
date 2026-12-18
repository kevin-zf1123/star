# 活动 Dust 范围工具合同

本文是[英文权威合同](../filter-dust-tool-contract.md)的阅读译本。活动 DUST 工具使用[普通七深扫描线 worker](../filter-dust-contract.md)，并保留独立的目标准入、单位、owner 坐标请求和物理 mask 变换。其配置及重复状态独立于 `FILTER_DUST`。

## 接口与所有权

```cpp
bool can_apply_filter_tool(const DocumentData&, FilterToolKind);
FillResult apply_filter_tool(DocumentData&, FilterToolKind,
    const FilterToolSettings&, bool use_millimeters,
    const std::optional<Rect>& bounds = {}, const BinaryMask* mask = nullptr,
    std::stop_token stop = {},
    const std::optional<RasterSelection>& selection = {});

// Member of Document; owns Dust publication and history.
FillResult apply_dust_tool(const FilterToolSettings&, bool use_millimeters,
    const std::optional<Rect>& bounds = {}, const BinaryMask* mask = nullptr,
    std::stop_token stop = {},
    const std::optional<RasterSelection>& selection = {},
    const std::string& label = "Dust");
```

Data API 传入 `FilterToolKind::Dust`。已提交的画稿内容使用 `Document::apply_dust_tool` 管理 Document history；该入口拒绝浮动内容和竞争的 modal ownership。Bounds 和返回的 dirty 矩形使用 owner 像素。Raw mask 采用 owner 尺寸；`RasterSelection` 保留物理 carrier 尺寸及偏移。同步调用在执行期间借用这些不可变 mask。Owner 和子 plane Common 原点不向请求增加平移。默认 bounds 为完整 owner。

Owner 必须可见、已解码且 operable，DPI 与尺寸为有限正值。当前 child 的 opacity mode 必须不等于4；除此以外允许当前 child 隐藏或非 raster。准入要求至少一个 marked、visible、busy 字段不等于1的 canonical raster child。执行按存储顺序访问全部 marked visible canonical raster child，包括 busy child。Unmarked current child 不参与执行。每个消费目标必须有 canonical 元数据、精确 backing，且 plane Common/offscreen DPI 相同。

全部目标准备私有候选。取消、非法输入、分配失败、几何溢出或累计资源耗尽丢弃所有候选，包括较早目标的 backing 与 payload dirty 前置变化。成功执行保留 Plane 身份与未触碰的共享 backing 指针。每个消费 plane 都设置 `pixels_changed`，即使请求 ROI 与页面交集为空。

## 单位与扫描线执行

活动设置通道接受像素1..20或有限毫米0.1..2，dust type 为0..2。像素尺寸截断 `binary64(binary64(double(px)/ownerDPI)*planeDPI)`。毫米尺寸使用 `rtDouble2Int(binary64(binary64(mm*planeDPI)*0x1.42850a142850ap-5))`。换算值必须有限且不超过 `INT32_MAX/2`。换算为零仍进入分量发现与源探测。

ROI 四边分别乘 `planeDPI/ownerDPI` 后向零截断，再由 worker 与页面求交。Worker 保留 LIFO 扫描线探测、报告矩形及其 visited 导出、typed 透明/相等谓词、写锁下源/邻居读取物化、R 低位 unsigned 邻色 key、WORD 绿色高字节筛选及 companion 游标保留。Exact2/16/24 的相等谓词恒为 false，可以探测整页。即使没有正尺寸分量通过上限，其稀疏 backing 行为仍可观察。

`12100001` 主 plane 查找首个 `11110002` sibling，找到后才检查 visibility。首项隐藏时不使用 companion，也不继续寻找后续项。Companion 按相同坐标和白键透明谓词生成初始不透明 cache。每个目标读取此前执行目标产生的候选状态。

## 物理 mask 清理

原始分量通过尺寸和严格 ROI 内含检查后才执行清理。先执行 raw range mask，再执行可选的投影选区。每次清理读取物理 carrier 位；逻辑选区 bounds 不代替实际位。Carrier 逻辑范围内缺失的块读作零，范围外的点保留成员关系。

令 `B` 为原始分量报告矩形，`O` 为 mask offset，`T` 为目标页面，`M` 为 carrier extent。以下矩形均包含四条边，各次除法向零截断。请求缩放直接计算 `ownerDPI/planeDPI`，独立于正向比例 `r=planeDPI/ownerDPI`。

```text
R = trunc0_edges(B * (ownerDPI/planeDPI)) + O
R.right += 1; R.bottom += 1
r < 1: skip cleanup and Optimize
otherwise k = trunc0(r), delta = -k*O
Q = R intersect trunc0_edges((T-delta)/k)
S = Q intersect M
J = delta + k*Q
```

`S` 内每个零 carrier 样本 `(u,v)` 清除正向 cell `[delta.x+k*u, delta.x+k*(u+1)) × [delta.y+k*v, delta.y+k*(v+1))` 内的成员位。正向 cell 保留负偏移边界，避免把整数向零截断误当像素归属。

Optimize 在裁剪 carrier extent 之前，枚举 `J` 触及的每个分量块。它检查整个逻辑导出块，包括 job 外保留的位；全零块被删除。因此 partial carrier 可以触发写入域之外的空块删除。邻色投票与 fill 随后消费剩余物理 mask。最终 fill 只要处理了存在的分量块，且 payload 不透明或目标 backing 存在，就报告执行；字节相同也满足条件。

重建程序把每个复制 cell 安全裁剪到逻辑目标。`k` 不整除256时，原版 `5E7BD0` 可能把 cell 放到当前块之前；复现该游标下溢不属于支持的内存合同。Offset 乘法超出 signed32 位坐标时原子拒绝。Bounds 及中间几何使用检查转换和较宽整数运算。

## 结果与历史边界

`changed_pixels` 统计最终 raw 差异，以及获得不透明白 backing 的 RGB24 样本。`changed` 取决于该计数。`storage_changed` 报告新物化的目标 backing。`performed` 报告正的 native 分量 damage，包括同值 fill；仅存储物化的发现过程可以让它保持 false。

正 damage 对每个目标报告的四边按 `ownerDPI/planeDPI` 映射，给 right/bottom 加1，再合并为 owner damage。合并后统一向四边扩1。没有目标 performed 时，dirty 保留输入 work 矩形以供刷新。因此不能只凭 dirty 面积决定是否记录历史。

Data API 发布准备好的 raster 存储与 payload dirty，由调用方管理 Document history。`Document::apply_dust_tool` 将每个消费 plane 的缩放 work ROI 裁到该 plane 页面后绑定，包括空交集。它在执行前冻结源字节，由冻结源构建每个 ROI snapshot，并在 `performed` 为 true 时记录一个 typed item。只要一个目标有正 damage，全部绑定目标都进入同一个 item。同值 fill 有正分量 damage 时也记录历史。

Undo 将每个相反方向的 ROI 惰性保存到完整尺寸的私有 offscreen，再把原始 ROI 复制到 live plane。Redo 复用保存的相反方向内容。回放按原始 owner 和 plane 身份解析目标，保留后设的选区、visibility 和 mark。各保存 ROI 之外的像素及探测 backing 在回放后保留。

成功的 storage-only 或 dirty-only 操作发布全部绑定 plane，推进 `state_generation` 并保留 Undo、Redo 两个方向，revision 保持不变。绑定及两个回放方向都置位消费 plane 的运行时 `raster_modified`，因此即使 ROI 为空或没有像素变化，`Document::modified()` 仍为 true。Save 清除此标记；Undo 后 Redo 返回保存时字节，仍可以是 modified。移除 dirty plane 后，该 plane 不再贡献 live document 的脏状态。

Canvas 使用此 Document 入口，并刷新 backing/prelude 结果。它只在 `performed` 时发送 modified 通知；通知条件与 plane dirty 标记独立。公开 `Plane` 布局包含 `raster_modified`，C++ 调用方需要重新编译。此标记仅是运行时状态，持久格式不变。

## Raw ROI 复制

History 在 canonical 1/2/8/16/24/32/64 位使用同坐标 `Copy(flag=1)` 语义。存在的源样本保留 raw packed code、alpha 为零的 gray/RGB，以及 ROI 外目标字节。精确的整页请求使用 CopyAll，深复制所有存在块及其 padding，并替换目标块拓扑。Helper 在裁剪超大请求之前检查整页条件；history binder 传入已裁剪 ROI。

| 深度 | 源存在时的部分复制 | 源缺失及末尾存储 |
|---|---|---|
| 1 / 2 | Raw 位/code；完整256x256块复制物理字节 | 完整块在遍历后删除；其余样本清零。部分宽度循环可以在 `(left,bottom)` 物化末尾 NextY 块 |
| 8 | Raw 字节；完整256x256块复制物理字节 | 完整块在遍历后删除；部分样本清零，没有末尾 NextY 块 |
| 16 / 24 | Raw alpha/gray 或 BGR 样本，保留潜在值 | 16位 typed clear 为零，24位为白。清除后的块仍存在；这些路径没有末尾游标块 |
| 32 | Raw BGRA；完整256x256块复制物理字节 | 完整块在遍历后删除；部分样本清为透明白。部分宽度复制可以物化末尾 NextY 块 |
| 64 | Raw16位 BGRA 样本 | 缺失源样本清为透明白，每行最后一个样本之后仍推进 NextX，可以物化 `(right,y)` 所在块 |

宽256、部分高度的复制保留目标其余物理行。末尾存储只在逻辑目标页面内创建。复制读取源时不物化源块，并保留 present-zero 块，除非选中的分支明确替换其拓扑。这些 history 复制不执行 Optimize。

## 上限与证据

Document 操作在冻结源、worker 目标、ROI snapshot 和历史准备之间共同核算存储和工作量。计费包括验证、guard 位图、栈增长、投票、源保留、探测、COW 块和比较。物理选区 witness 预先计入两次完整扫描，并逐行检查取消。操作先准备历史容量，再最终检查源字节、身份、选区 generation 和 Document ownership；随后发布不再分配或调用回调。过期工作被拒绝时保留较新的重入编辑。这些上限、检查几何、安全 cell 写入及原子失败属于现代策略。

静态依据使用 PaintMan6.6.0.0 x86 与 rcwCmn6.5.8.0。PaintMan提供 query `57A560/63BC20`、driver `57A670`、DPI 四边变换 `61F770/61F9A0`、worker `6614D0`、cleanup `660B70 -> 5E8700 -> 5E7120/5E7530/5E7BD0`，以及 history 绑定/回放 `44C4E0/44C690/44C8F0`。rcwCmn提供 `GetBlockArea`、`OptimizeBlock1Bit`、逐深度 Copy 和 CopyAll。Native 绑定和回放调用 plane `63B830/63B840`，两者均递增 dirty counter。`43CDD0 -> 61F4E0 -> 60DA40` 检查该 live counter，Save 经 `43CE60 -> 61F530 -> 63B820` 将其清零。

`tests/filter_dust_tool_contracts.cpp` 检查 marked/busy 准入与执行、空 ROI 前置变化、七深零尺寸探测、lookahead、raw2 谓词、unsigned 投票、同值 damage、mixed-DPI 正向 cell、负偏移、partial-carrier Optimize、安全跨块 cell、companion 查找/游标行为、累计上限及取消/分配回滚。`tests/filter_dust_history_contracts.cpp` 检查 packed/raw 常量、七深拓扑与 ROI 回放、同值 history、保留双向历史的 storage/dirty-only 发布、Save/Undo/Redo 脏状态、移除 owner、目标重排、分配/取消回滚、末尾重入及选区 witness 上限。这些是由静态重建得到的 core 检查。原版运行像素、任意 x87 状态、UI 手势、Windows、鼠标及真实数位笔验证未覆盖。

```sh
cmake --build build/macos-arm64 --target paintman_filter_dust_history_contracts paintman_filter_dust_tool_contracts paintman_filter_dust_contracts paintman_filter_tool_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts paintman_clipboard_contracts paintman_floating_contracts paintman_floating_transform_contracts paintman_selection_indication_history_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_dust_history|filter_dust_tool|filter_dust|filter_tool|filter|filter_selection|document_history|native_cel_interop|clipboard|floating|floating_transform|selection_indication_history)_contracts$'
```
