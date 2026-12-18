# AutoContrast 合同

本文是[英文权威合同](../filter-auto-contrast-contract.md)的阅读译本。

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

`FilterKind::AutoContrast` 使用 `std::monostate` 参数，接受 canonical RGB24、RGBA32 与 RGBA64。原版 binder 根据 Common 元数据选择 BYTE/WORD 表，因此 `DocumentData` adapter要求各 plane 的 Common depth 与 raster depth 相同。选区坐标与同 DPI 准入沿用[滤镜选区合同](../filter-selection-contract.md)。

Worker 保留源 backing，在私有 tile 和表中计算，成功后一起发布像素与存储变化。`Applied` 且 `changed_pixels == 0` 表示仅物化存储，调用方按 `modified()` 发布。`Document::transact` 为此类结果提供一条历史。拒绝、分配失败或取消时，全部原始字节与 backing 指针保持不变，包括 Document 请求中较早处理的兄弟目标。

## 统计与物理存储

第一遍保留原版转置遍历：外层 `0..height-1`，内层 `0..width-1`，读取 `(x=outer,y=inner)`。非正方形图像的有效样本为左上 `min(width,height)` 正方形，其余访问采用 getter 的越界色。每个样本都统计 RGB，不受 alpha、选区、plane 固定色或 opacity mode 影响。

|目标|写锁物化后的有效缺块|越界 getter RGB|
|---|---|---|
|RGB24|白 BGR|白色|
|RGBA32|白 BGR、alpha 0|黑色|
|RGBA64|白 BGR WORD、alpha 0|黑色|

两遍统计都使用原版写锁。第二遍按普通行访问完整逻辑图像，因此最终应用之前，逻辑 surface 的全部 tile 均存在。新块包含完整物理 clear 值，包括 padding。重建可以在第一遍之前分配这些私有白块，因为其 clear RGB 给出相同统计；失败或取消不发布这些块。

三张表初始化为 identity，各含 256 个 BYTE 或 65,536 个 WORD 项。选择范围后，第二遍只替换该通道在实际逻辑 RGB 中观察到的表项。仅由越界 getter 贡献的值若未在逻辑图像出现，仍保留 identity。因此 mode 4 的 alpha 或 RGB24 padding 可能命中 identity 表项。

## 区间与构表算术

区间查询扫描 250 个 BYTE bin 或 63,750 个 WORD bin，维护阈值簇、首末非零样本和两个 Boolean 输出。两种精度的新簇 high 都初始化为 literal 249。进入 gap 后，随后三十个低计数 bin 结束活动簇；此后第一个超过阈值的 bin 先清 gap，另一个 bin 才能新建簇。

|簇数|范围与标志|
|---|---|
|零|只扫描 0..249，初始 low 249/high 0，两个标志均保留 true|
|一|取其端点；跨度不大于 100 时回退到完整初始扫描域的首末非零样本并提前返回|
|二|按 unsigned 32-bit `>= 10` 判断各跨度；只有一个合格时取它，否则取第一个 low 与第二个 high。跨度不大于 100 时回退到第一个簇并提前返回|
|多于二|第一个 high 与第二个 low 相距大于 30 时写入第一个 low，否则保留调用方原 low；high 取末簇 high|

提前回退清 clustered 标志，并以 `high-low > 100` 设置 wide 标志。其他分支保留两个 true，并把最终 0..1 范围扩展为 0..maximum；提前返回绕过该扩展。端点初始为 maximum，后续阈值重试保留其值。

阈值采用存回 binary64 的算术：`base = trunc(area * 0.0001)`，初始 `factor = 0.9`，最多三次计算 `trunc(base * factor)`；每次未成功后将 `factor = factor - 0.2` 存回。第三个 factor 为 `0x1.fffffffffffffp-2`，因此 base 2 的阈值是 1、1、0。任一通道保留 clustered 标志即停止重试。

所有 wide 均为 false 时，公共 low 为 0、span 为 maximum。否则，若有 clustered 为 true，则把非 clustered 通道的端点清为零；选择最大的 signed span，并列时按 B、G、R 优先。公共映射为：

```text
scale = signed16(RT(binary64(binary64(maximum / span) * 100)))
q = trunc_toward_zero((value - common_low) * scale / 100)
BYTE blue only: q = signed16(q)
table[channel][value] = clamp(q, 0, maximum)
```

`RT` 沿用 `rtDouble2Short` 的千分位规则，包括恰好半值向零。负 span 也参与同一计算。Span 为零时，原版普通 masked x87/CRT 路径给出 AX 0，重建直接使用 scale 0；只模拟该值，不修改宿主浮点异常状态。合法乘积在 signed 32-bit 范围内，重建使用更宽整数计算乘积。

独立常量包括：全 BYTE 白色统计通过 low 249/span -249/scale -102 把白映射为黑。20,164 个灰样本 `{10:1,11:1,255:20162}` 得到 low 10/span 1/scale 25,500，白映射为 RGB `(255,255,0)`，因为只有蓝色在除法后再窄化。WORD 样本 `[250..260]`、`[1000..1010]`、63,748、63,749 以及白色得到 low 250/span -1/scale 100，把 63,749 映射为 63,499。

## 最终应用与持久化

统计与构表之后，bounds 和真实 mask 位才门控最终当前样本。普通 RGBA 使用非零存储 alpha；mode 4 通过红表映射 alpha。普通 RGB24 使用第四物理字节门控，mode 4 映射该字节；它可能属于未选邻点或 padding。布局见[RGB24 合同](../filter-rgb24-contract.md#physical-layout-and-writes)。Mode 5 不为该共享 worker 增加白键检查。

统计后缺块已经存在，因此 AutoContrast 不进入普通 RGB24 LUT worker 的缺块 RectFill 快路。最终允许访问的第四字节若越过物理块，完整 RGB24 候选拒绝；mask 可在访问之前排除该点。

Raster/DocumentData region adapter在bounds非空而mask为空时也可发布新块。裁剪后的bounds为空则在统计前返回 `Unchanged`，这是现代no-op策略。显式Raster `coverage_only`执行模拟binder的mode4 worker；adapter保留自身目标遍历及完整请求发布策略。[普通AutoContrast文档驱动](../filter-auto-contrast-document-contract.md)则先统计，再执行最终空矩形/低深正常false门，使用逆向Common-DPI选区和typed普通/cached history，并在正常false后保留前序成功sibling。其命令query拒绝current mode4，但current为其他mode时允许处理marked mode4 sibling。

Worker 保留已分配块与 latent RGB。Undo/Redo 恢复物理存储。Canonical CEL/DGA 保存独立执行[native Optimize](../native-storage-contract.md)：删除透明 RGBA 块，以及逻辑 BGR 全黑的 RGB24 块；非空保留块的 padding 不变。滤镜发布与保存后的拓扑是不同状态。

## 限制与证据

目标要求 DPI 正且有限，尺寸为正且可转换为原始坐标，面积可以表示，tile 坐标合法且字节数精确匹配。全部 AutoContrast 兄弟目标共同核算工作量和存储。计费包括四次逻辑遍历、数值计算、完整物理 tile 初始化/克隆、保留源字节、map 副本和 histogram/table scratch。Raster/DocumentData adapter对1/2/8/16位及Common/raster精度不一致时原子拒绝。普通Document driver私有执行低深统计，再在最终worker返回正常false后恢复该child。

静态目标为 PaintMan 6.6.0.0、rcwCmn 6.5.8.0 与配套 rtwUtl 分析。PaintMan 提供范围查询 `65E230`、BYTE/WORD worker `65E740/65ECA0`、binder `65F230`、identity 初始化 `614AD0` 与最终应用 `654220`。rcwCmn 提供 `MoveCursor`、写锁分配、typed getter 和 clear 值。rtwUtl 定位 `rtDouble2Short@1100EED0`；其 CRT 路径 `_modf@1101C730`、`__modf_default@1101FB0A`、`__ftol2@1101C50C` 给出 masked invalid 转换下的零跨度值。

`tests/filter_auto_contrast_contracts.cpp` 覆盖独立数值常量、转置采样及各深度的越界色、唯一零 alpha 极值、observed identity 表项、实际选区、mode 4/5、缺块拓扑、共享限制、畸形输入、取消、分配失败、Document 发布/历史与 canonical CEL 保存重开。既有范围夹具使用正方形图像隔离算术；专用非正方形用例验证坐标行为。

```sh
cmake --build build/macos-arm64 --target paintman_filter_auto_contrast_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_rgb24_contracts paintman_filter_tool_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts paintman_adjust_render_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_auto_contrast|filter|filter_selection|filter_rgb24|filter_tool|document_history|native_cel_interop|adjust_render)_contracts$'
```

这些属于静态重建与重建 core 检查。原版执行、任意 x87 控制状态、runtime 像素 golden、其他原版版本、UI/UX、Windows 与实体输入仍为独立证据。采样预览保留RGBA边界；普通命令接受使用独立Document driver。该core合同不新增CLI滤镜语法。
