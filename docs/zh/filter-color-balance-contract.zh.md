# ColorBalance 滤镜合同

本文是[英文权威合同](../filter-color-balance-contract.md)的阅读译本。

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

`FilterKind::ColorBalance` 在 canonical RGB24、RGBA32 和 RGBA64 接受 `ColorBalanceSettings`。RGB24 色序为 4，RGBA 为 3。每个通道参数接受任意有限 double。绝对值超过 100 时，worker 按下方公式归一化。`keep_luminosity` 由设置存储保留，像素执行忽略它。1/2/8/16 位保留原版在分配之前直接拒绝的行为。

Worker 保留不可变源 backing，并准备私有输出。无效输入、取消、分配失败和超限保留所有输入字节及指针。DocumentData adapter 先准备全部消费目标，再一次发布；修改的 plane 设置 `pixels_changed`。Mode 4 处理当前 plane，其他模式沿用可见兄弟目标策略。调用方按 `modified()` 通过 `Document::transact` 发布并记录 history。

[普通 Document 驱动](../filter-color-document-contract.md)独立实现原版 query/marked 遍历、inverse Common-DPI 选区、正常 false 的 source-lock 发布及 typed 普通/cached history。本文的 Raster/DocumentData adapter 保留各自的目标与事务发布策略。

## 通道算术

ColorBalance 转换存储 RGB，包括零 alpha 情形，并保留 alpha。`coverage_only`、`white_is_transparent`、plane 固定 RGB 和 mode 4/5 不改变像素算术。RGB24 和 RGBA32 使用 BYTE 通道，`M=255`；RGBA64 使用完整 WORD 通道，`M=65535`。

数值 profile 使用最近舍入、53 位有效精度及显式 binary64 存储。对每个输入通道 `v` 及其参数 `a`，原版 helper 计算：

```text
if abs(a) > 100:
    a = store_binary64(round53(round53(a*100)/abs(a)))
q = round53(1.0/M)
u = store_binary64(round53(q*v))
p = pow(0.5, round53(a*percent))
mapped = store_binary64(round53(pow(u,p)*M))
output = trunc0(mapped) & M
percent = 0x1.47ae147ae147bp-7
```

归一化在乘除中保留 x87 指数范围。重建先取 `m=frexp(a,&e)`，再以分开的 binary64 舍入计算 `(m*100)/abs(m)`。约去精确二次幂，既保留 53 位有效结果，也允许 `DBL_MAX` 等有限参数而不发生宿主中间值溢出。归一化结果可与精确 100 相差一个 ULP；改用 `clamp(a,-100,100)` 会改变中间值。

Worker 先计算倒数，再乘各通道。`q*v` 与 `v/M` 的舍入可不同。中性参数下，BYTE 和 WORD RGB `(33,37,41)` 均变为 `(32,36,40)`。WORD `(264,1056,4224)` 变为 `(263,1055,4223)`。因此中性设置仍需执行转换。

|深度|输入 RGB|参数 RGB|输出 RGB|
|---|---|---|---|
|BYTE|`(1,64,128)`|`(-100,100,100)`|`(0,127,180)`|
|WORD|`(1,64,128)`|`(-100,100,100)`|`(0,2047,2896)`|
|WORD|`(4660,32769,65534)`|`(12.5,-37.25,63.125)`|`(5803,26716,65534)`|
|WORD|`(257,32769,65534)`|`(-99.75,33.3,-0.125)`|`(1,37801,65533)`|

原版以 R、B、G 顺序计算独立通道，最终将 `__ftol2` 结果经 AL 或 AX 窄化。重建保留该顺序和截断，并为固定请求参数预计算 powers。合法值保证数学结果有限且位于 `[0,M]`，不增加 RGB clamp。一般幂函数使用宿主 libm 参考模型；不声明与原 MSVC CRT 的全部舍入边界一致。中性夹具使用指数 1。

## 选区与物理 backing

Raster bounds 与 coverage 使用目标局部坐标。Document bounds 按 owner layer 原点平移，子 Common 原点不增加平移。DocumentData adapter 带选区执行要求文档、owner、plane Common 与 raster DPI 相同，遵守[选区合同](../filter-selection-contract.md)。Bounds 和真实 mask 位先门控当前 RGB 样本，再执行转换及第四物理字节访问。

裁剪后 bounds 非空时，缺失 tile `(0,0)` 在 mask 位判断之前物化。其完整 backing 在 RGB24 为白 BGR，在 RGBA32/64 为白 RGB、零 alpha。其他缺块保持缺失。非空工作矩形即使 mask 全零，也发布左上分配。已有 tile 保留原始物理 padding 和未选中字节，identity 输出保留 backing 指针。

原版 RGB24 循环无条件复制 `temporary[p+3]=original[p+3]`，以步长 3 转换当前 BGR 样本。第四字节属于下一物理样本、行或 padding。重建省略从不可变源复制原值的写入，保留拥有的邻字节。实际选中的逻辑样本若位于 tile 局部 `(255,255)`，会在 tile 外读写；重建在访问前拒绝完整候选。真实 mask coverage 可以排除该点。非左上的缺块即使物理角点在 bounds 内，也在像素访问前跳过。`x=255,y<255` 的第四字节仍位于 tile 内，可以安全处理。

裁剪后为空的 bounds 按公共 no-op 策略，在分配前返回 `Unchanged`。原版先锁定两个左上 surface，再判断 ROI 相交，因此 false 返回可以保留 original 左上分配。普通 Document driver 在正常 false 时保留该分配，与 core 原子发布独立。成功 identity 扫描在 backing 也未变时映射为公共 `Unchanged`。

透明 RGBA backing 物化时可以返回 `Applied` 且 `changed_pixels == 0`。RGB24 左上分配统计新 tile 中全部逻辑样本，因为缺失像素获得不透明白存储；这是重建计数，原版只返回 Boolean。已有 RGB 变化统计选中样本，包括零 alpha 下的潜在 RGB。Undo/Redo 恢复完整物理字节和缺块拓扑。Canonical CEL/DGA 保存独立应用[native Optimize](../native-storage-contract.md)，可以移除完全透明 backing，并保留白 RGB24。

## 限制与证据

准入要求 DPI 为正且有限，尺寸为正且可转换为原始坐标，面积可以表示，tile key 在范围内，backing 字节数精确匹配。消费的 ColorBalance plane 共同核算存储和工作量。工作量包括两倍逻辑面积、tile 访问、每个转换样本 64 单位，以及完整物理 tile 初始化或克隆。存储包括保留的源 backing、map 开销和私有 tile。验证和限额先于空 bounds 处理。详见[资源核算](resource-accounting-contract.zh.md)。

静态目标为 PaintMan 6.6.0.0 x86 与 rcwCmn 6.5.8.0。PaintMan 提供构造 `65C3C0`、archive `65C480`、数学 helper `65C6E0`、worker `65C9A0` 和 binder `65D450`。命令 40113/40114 共用该 helper，repeat 归一为 139A。Worker 的 `arg_4` 为 temporary destination，`arg_8` 为 original source；binder 在处理前完整复制源，仅成功时复制回去。BYTE 转换始于 `65D272`；WORD 路径向同一 helper 传 `65535.0` 和完整原始 WORD 值。

Helper 的 binary64 常量为 `percent=0x3f847ae147ae147b`、`0.5=0x3fe0000000000000`、`255=0x406fe00000000000`、`65535=0x40efffe000000000`。rcwCmn 提供 typed clear 值、左上写锁分配、tile 存在性判断和保留完整物理字节及缺块拓扑的整面 `CopyAll`。

`tests/filter_color_balance_contracts.cpp` 检查独立 BYTE/WORD 与中性常量、完整 WORD 精度、非整及极大有限参数、忽略的 keep 标志、mode 与 alpha、精确物理 backing、选区、左上分配、缺块跳过、RGB24 末尾拒绝、累积限额、畸形输入、取消、分配失败、混合深度 Document 发布、回滚、真实 history 与 canonical CEL 保存重开。

```sh
cmake --build build/macos-arm64 --target paintman_filter_color_balance_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_rgb24_contracts paintman_filter_hsv_contracts paintman_filter_unsharp_contracts paintman_filter_gaussian_low_contracts paintman_filter_tool_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts paintman_adjust_render_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_color_balance|filter|filter_selection|filter_rgb24|filter_hsv|filter_unsharp|filter_gaussian_low|filter_tool|document_history|native_cel_interop|adjust_render)_contracts$'
```

本合同覆盖 core 行为与静态重建。采样预览与自定义 clear 值保持独立；普通命令接受使用 Document driver。原版 runtime 像素、任意浮点控制状态、其他原版版本、Windows 和实体输入仍未验证。
