# 固定卷积的低位深行为

本文是[英文权威合同](../filter-convolution-low-contract.md)的阅读译本。

## 接口与目标准入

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

这些公共 core 入口对 `SharpSoft`、`SharpHard`、`BlurSoft` 和 `BlurHard` 接受 `std::monostate` 参数。普通 32/64 位路径应用现有固定 kernel。低位深路径遵循原版 worker 的深度分支：

|Raster 深度|Canonical 色序|低位深执行|
|---|---|---|
|1、2、8、16|0|成功但内容不变，返回 `Unchanged`；保留全部字节与缺块拓扑|
|24|4|存储 BGR 与 padding 做 identity copyback；在选区之前把缺失左上 tile 物化为白色|

四种预设的低位深行为相同。Plane mode 4/5 与显式执行选项保持该行为。Worker 使用实际 raster 深度。Bounds 与 coverage 遵循[选区合同](../filter-selection-contract.md)：Raster 坐标为目标局部坐标；Document bounds 按 owner layer 原点平移，coverage 已在 owner 局部坐标。带选区的 Document 目标要求文档、owner、plane Common 与 raster DPI 相同。

[普通固定滤镜 Document 驱动](../filter-convolution-document-contract.md)独立于这些 Raster/DocumentData adapter，提供原版 query/marked 遍历、inverse-DPI copyback 与 Boolean typed history。RGBA 计算在选区前物化完整 source；mode4 只卷积 alpha。

## RGB24 存储与选区

原版 binder 创建深度、尺寸和 DPI 匹配的临时 surface，并完整复制源。卷积 worker 仅写 32/64 位目标，因此 RGB24 临时字节保持相同。Copyback 在判断选区或遍历像素之前，对源与临时 surface 的 `(0,0)` 加写锁。因此缺失的左上 tile 会成为完整白色 BGR 块，包括其物理 padding。

|输入 backing|成功输出|
|---|---|
|左上 tile 存在|保留相同物理字节与 backing 指针|
|左上 tile 缺失|只分配该 tile，全部填为 `0xff`|
|其他 tile 存在|保留相同物理字节与 backing 指针|
|其他 tile 缺失|保持缺失|

Bounds 不相交、矩形为空或 mask coverage 全零时，也会发生左上块分配。选区在分配之后门控 copyback 样本，不抑制该存储副作用。257×257 图像原先只有 tile `(1,1)`，选择 `(256,256)` 后会存在 `(0,0)` 和 `(1,1)`，`(1,0)`、`(0,1)` 仍缺失。全零 mask 得到相同拓扑。

RGB24 copyback 以三字节步长为每个选中样本复制四字节。第四字节属于下一物理像素或行。源和临时字节相同，所以重建可省略这些 identity copy，保留原 backing。物理局部坐标 `(255,255)` 的第四字节位于完整 tile 外。若已存在或新物化的 tile 中该逻辑样本被选中，重建在访问未拥有字节前拒绝完整候选。Mask 或矩形排除该样本时允许执行；仍缺失的非左上 tile 会跳过。这种原子拒绝是现代安全策略，不为原版未拥有字节定义数值。

## 发布、历史与限制

RGB24 物化成功返回 `Applied`。`changed_pixels` 为左上 tile 的逻辑面积：缺失像素获得不透明白色存储。已有 identity 输出返回 `Unchanged`，包含带选区的 RGB24 impulse。1/2/8/16 位 bypass 也返回 `Unchanged`。

Worker 私有准备分配；取消、分配失败、畸形输入或不安全访问保留全部原字节与指针。Document 一次原子发布全部消费目标，仅对有变化的 plane 设置 `pixels_changed`。现有目标策略在 mode 4 只处理当前 plane，其他模式处理可见 raster 兄弟目标。较晚兄弟目标拒绝时，不发布较早变化。

调用方按 `modified()` 决定是否通过 `Document::transact` 发布一条历史。成功的低位深 bypass 在调用方跳过发布时保留 history 与 dirty。原版 driver 则把 worker 的 Boolean 成功视为完成滤镜，即使内容无变化也可能记录历史；该 driver 策略独立于 core 返回值。已发布 RGB24 物化的 Undo/Redo 恢复完整物理 backing 与缺块拓扑。Canonical CEL/DGA 保存独立应用[Optimize 合同](../native-storage-contract.md)，白色 RGB24 块会保留。

目标要求 DPI 为正且有限，尺寸为正且可转换为原始坐标，面积可以表示，tile key 在范围内，字节数精确匹配。消费的低位深兄弟目标累计工作量和存储。工作量包含 tile 访问、RGB24 两次逻辑扫描，以及需要时的完整物理初始化。存储包含保留源 backing、tile map 开销及私有白色 backing。详见[资源核算](resource-accounting-contract.zh.md)。重建省略可证明字节相同的原版临时复制。

## 静态来源与行为检查

选定目标为 PaintMan 6.6.0.0 x86 与 rcwCmn 6.5.8.0。PaintMan 通过 `65F650`、`65F760`、`65F870`、`65F980` 把四种预设绑定到 `6579F0`。该 wrapper 克隆源、调用 `651C30`，成功后调用 `656980`，并保留原 worker 的 Boolean。`651C30` 只对 32/64 位进入卷积分支，对其他深度返回成功；`656980` 接受 24/32/64 位，对 1/2/8/16 位返回失败。其 `(0,0)` 锁早于 ROI；`657042` 检查源块存在，`657228` 复制四条 BYTE lane。

rcwCmn 把 RGB24 vtable `+0xe0` 映射到 `RCVOffscreen24Bit::Copy`。Thunk 向 `CommonCopy` 追加零 extra 参数；尺寸匹配、原点全零、深度相同的整幅复制进入 `CopyAll`。`CopyAll` 保留完整物理源块与缺块拓扑。`RCVOffscreenAutoLock::Lock` 在有效 cursor 上进入 `SetCurrentBlock`、`LockBlock`；RGB24 的 `ClearBlock` 虚槽按默认 `0xffffff` 填满新物理块。卷积 worker 的 `(-1,-1)` 锁没有有效块，因此更低位深的 bypass 保留缺块拓扑。

`tests/filter_convolution_low_contracts.cpp` 检查四种预设的 1/2/8/16/24 位行为、mode 4/5、独立 RGB24 impulse 与 sentinel padding、空/不相交/带洞选区、左上物化、跳过缺失块、选中物理末样本时拒绝、共享限制、畸形输入、取消、分配失败、混合深度 Document、完整请求回滚、真实 history 与 canonical CEL 保存重开。

```sh
cmake --build build/macos-arm64 --target paintman_filter_convolution_low_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_rgb24_contracts paintman_filter_auto_contrast_contracts paintman_filter_tool_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts paintman_adjust_render_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_convolution_low|filter|filter_selection|filter_rgb24|filter_auto_contrast|filter_tool|document_history|native_cel_interop|adjust_render)_contracts$'
```

这些检查以静态恢复为依据验证重建 core 行为。原版 runtime 像素、其他原版版本与平台/设备验收保持独立。普通命令接受使用 Document driver，采样预览保留 RGBA 边界；本合同不增加 CLI 滤镜语法。
