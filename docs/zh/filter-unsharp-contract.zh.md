# Unsharp 滤镜合同

本文是[英文权威合同](../filter-unsharp-contract.md)的阅读译本。

## 接口与所有权

```cpp
FilterResult apply_filter(Raster&, FilterKind, const FilterSettings&,
    const FilterExecutionOptions&, std::stop_token = {});
FilterResult apply_filter_region(Raster&, FilterKind, const FilterSettings&,
    Rect, const FilterExecutionOptions& = {}, std::stop_token = {},
    const std::optional<RasterSelection>& = {});
FilterResult apply_filter_region(DocumentData&, FilterKind,
    const FilterSettings&, const std::optional<Rect>&, std::stop_token = {},
    const std::optional<RasterSelection>& = {});
```

`FilterKind::UnsharpMask` 在 canonical 1/2/8/16/24/32/64 位接受 `UnsharpMaskSettings`。RGB24 以下色序为 0，RGB24 为 4，RGBA 为 3。`range` 要求 1..100，`contain` 要求 0..255，`strength` 要求 1..500。Worker 使用实际 raster 深度。

每个请求保留不可变源 backing，并准备私有输出。取消、畸形输入、分配失败或超限时，完整输入及 backing 指针保持不变。DocumentData adapter 一次发布全部消费 plane，并将每个修改的 payload 标记为 `pixels_changed`。Mode 4 选择当前 plane，其他模式沿用可见兄弟目标策略。调用方按 `modified()` 发布时，由 `Document::transact` 提供 history。

[普通 Document 驱动](../filter-color-document-contract.md)独立实现原版 query/marked 遍历、inverse Common-DPI 选区、正常 false 的 source-lock 发布及 typed 普通/cached history。本文的 Raster/DocumentData adapter 保留各自的目标与事务发布策略。

## Typed 算术

1/2/8/16/24 位进入原版成功 identity 分支。已有物理字节及 padding 保持不变，并遵守下方左上分配规则。RGB24 使用整面 `CopyAll`，没有逐样本第四字节访问或物理末尾拒绝。

RGBA32 和 RGBA64 转换存储 RGB，包括零 alpha 下的潜在 RGB，并保留中心 alpha。`coverage_only`、`white_is_transparent`、plane 固定 RGB 和 opacity mode 4/5 不改变像素算术。设 `r=range`、`t=contain`、`s=strength`，所选输出中心 `(x,y)` 位于 `W` 乘 `H` raster：

```text
N = (min(W-1,x+r)-max(0,x-r)+1)
  * (min(H-1,y+r)-max(0,y-r)+1)

RGBA32: mean[c] = sum(valid square neighborhood BYTE RGB[c]) / N
RGBA64: mean[c] = center WORD[c] / N

d = center[c] - mean[c]
mapped = center[c] - trunc0(d/2)       if abs(d) <= t
         center[c] + trunc0(s*d/100)   otherwise
output[c] = clamp(mapped, 0, depth == 32 ? 255 : 65535)
```

方形包含中心并裁到图像边界。整数除法向零截断。两种深度的 `contain` 都保持原始 0..255 值。WORD 通道保留完整 16 位。Canonical 64 位邻域循环调用的虚函数 `GetColor` 槽返回常量零，循环前中心值作为累加初值。因此，即使输入为常量色，也计算 `center/N`。

`r=1,t=0,s=50` 时，3 乘 3 的常量 WORD RGB `(1000,2000,3000)` 在中心变为 `(1444,2889,4333)`，角点变为 `(1375,2750,4125)`。WORD RGB `(510,1000,60000)` 在 `N=2,s=100` 时，`t=255` 得 `(383,1500,65535)`，`t=254` 得 `(765,1500,65535)`。BYTE 中心 99、两个邻点 104 的均值为 102：`t=3,s=50` 得 100，`t=2` 得 98。

合法输入的 `N <= 40401`，BYTE 邻域和最多 10,302,255，WORD 强度乘积最多 32,767,500。有符号 32 位算术足够。BYTE 实现对不可变源样本使用水平和与垂直前缀，保留整数结果，并避免在每个输出中心扫描整个方形。

## 选区与稀疏 backing

Raster bounds 与 coverage 使用目标局部坐标。Document bounds 按 owner layer 原点平移，子 Common 原点不增加平移。DocumentData adapter 带选区执行要求文档、owner、plane Common 与 raster DPI 相同，遵守[选区合同](../filter-selection-contract.md)。Bounds 和真实 mask 位先门控 RGBA 输出中心，再执行邻域工作。BYTE 保留选区外的完整源邻域。WORD 的 `N` 仍使用完整裁剪方形，尽管邻域 getter 贡献零。

Bounds 裁剪后非空时，缺失 tile `(0,0)` 在 mask 位判断前物化。完整物理 backing 初始化如下：

|深度|新 backing|
|---|---|
|1/2/8/16|每字节零|
|24|每个 BGR 字节 255|
|32/64|白 RGB、零 alpha|

低位深 identity 执行仅分配这个左上 tile。RGBA 还会物化包含实际选中输出中心的每个 tile，即使 RGB 保持不变。零 mask 仅保留左上分配。已有 tile 除选中 RGB 变化外保留完整原始字节，identity 输出保留原指针。有效但缺失的 BYTE 源样本贡献白 RGB、零 alpha。仅用作源 halo 的缺块在最终结果中保持缺失。

原版 binder 将源复制到匹配 temporary，运行 worker，并在 Boolean 成功时复制回去。源邻域的游标移动可能分配 halo tile，但 `CopyAll` 会删除 temporary 中缺失的源侧独有块。直接采样 typed 默认值可得到相同最终值与拓扑，同时避免保留这些瞬态分配。

`Applied` 且 `changed_pixels == 0` 用于发布低深度全零块和透明 RGBA 的存储变化。RGB24 左上物化统计新 tile 中全部逻辑样本，因为公共 raster 视图从缺失变为不透明白。该计数是重建约定，原版 worker 返回 Boolean。RGBA 转换统计存储 RGB 差异，包括零 alpha RGB。

裁剪后为空的 bounds 按公共 no-op 策略，在分配前返回 `Unchanged`。原版在 ROI 相交之前锁定两个左上块，随后返回 false；binder 跳过 copyback，但不恢复原始源锁定造成的分配。普通 Document driver 在正常 false 时保留该分配，与 core 原子事务策略独立。

Undo/Redo 恢复完整物理字节和缺块拓扑。Canonical CEL/DGA 保存独立应用[native Optimize](../native-storage-contract.md)：全零 coverage 块和完全透明 RGBA 块可以消失，白色 RGB24 backing 保留。执行本身保留这些 tile。

## 限制与证据

准入要求 DPI 为正且有限，尺寸为正且可转换为原始坐标，面积可以表示，tile key 在范围内，backing 字节数精确匹配。消费的 Unsharp plane 共同核算存储和工作量。工作量包括 tile 访问、RGBA 的两倍逻辑面积、完整物理 tile 初始化或克隆、BYTE 前缀准备，以及每个选中 RGBA 样本 16 单位。存储包括保留 backing、map 开销、私有 tile 和复用的 BYTE 前缀缓冲。验证和限额先于空 bounds 处理。这些是重建策略。

静态目标为 PaintMan 6.6.0.0 x86 与 rcwCmn 6.5.8.0。PaintMan 提供 binder `66CE80`、worker `655E90`、选区状态与 mask 门、BYTE 循环 `6562C2–656389`、WORD 循环 `656642–65671D` 及到 `656863` 的算术与 setter。Binder 将原始源作为 worker `arg_4`，temporary 输出作为 `arg_8`。两个 surface 都在 ROI 相交前锁定 `(0,0)`。

rcwCmn 提供 canonical 64 位构造、虚表、`1050C3E0` 的零返回 `GetColor` 别名、typed `ClearBlock`、`MoveCursor` 分配与整面 `CopyAll`。实际 PaintMan `rcwCmn.dll` 中，`1059A220` 虚表槽保存 `1050C3E0`，目标字节为 `33 C0 C3`。该静态派发定义上方 WORD 公式。

`tests/filter_unsharp_contracts.cpp` 检查独立 BYTE/WORD 常量、raw 阈值、边界计数、alpha 与 mode、全部七种 canonical 深度、稀疏拓扑、零 mask、物理 padding、RGB24 末样本、共享限额、畸形输入、取消、分配失败、混合深度 Document 发布、回滚、真实 history 与 canonical CEL 保存重开。

```sh
cmake --build build/macos-arm64 --target paintman_filter_unsharp_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_rgb24_contracts paintman_filter_auto_contrast_contracts paintman_filter_convolution_low_contracts paintman_filter_hsv_contracts paintman_filter_tool_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts paintman_adjust_render_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_unsharp|filter|filter_selection|filter_rgb24|filter_auto_contrast|filter_convolution_low|filter_hsv|filter_tool|document_history|native_cel_interop|adjust_render)_contracts$'
```

这些检查建立重建 core 与静态恢复的对应行为。原版执行、runtime golden 与其他原版版本仍为独立证据。普通命令接受使用 Document driver，采样预览保留独立 UI profile。Windows 和实体输入仍未验证。
