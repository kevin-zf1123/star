# HSV 滤镜合同

本文是[英文权威合同](../filter-hsv-contract.md)的阅读译本。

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

`FilterKind::Hsv` 在 canonical RGB24、RGBA32 和 RGBA64 上接受 `HsvSettings`。Hue 为 `[-180,180]` 内的有限角度调整；saturation 与 brightness 为 `[-100,100]` 内的有限百分比。RGB24 的 canonical 色序为 4，RGBA 为 3。1/2/8/16 位保留原版 worker 的拒绝。Worker 使用实际 raster 深度；WORD 样本在完整转换过程中保持 16 位数值。

每个请求保留不可变源 backing，在私有输出 tile 中准备结果。取消、无效输入、分配失败、限制耗尽和不安全物理访问保留全部输入字节与 backing 指针。DocumentData adapter 在一次发布前准备所有消费目标。有变化的 plane 设置 `pixels_changed`；调用方发布 `modified()` 为真的结果时，由 `Document::transact` 提供历史。

[普通 Document 驱动](../filter-color-document-contract.md)独立实现原版 query/marked 遍历、inverse Common-DPI 选区、正常 false 的 source-lock 发布及 typed 普通/cached history。本文的 Raster/DocumentData adapter 保留各自的目标与事务发布策略。

## 存储通道与选区

HSV 转换存储 RGB，即使 alpha 为零也会执行。它保留 alpha lane，在像素算术中忽略 `coverage_only`、`white_is_transparent`、plane 固定 RGB 及 opacity mode 4/5。Mode 4 仍通过现有 Document 目标策略选择当前 plane；其他模式消费可见 raster 兄弟目标。

|目标|RGB 输入/输出|保留 lane|
|---|---|---|
|RGB24|步长 3 的 BYTE B、G、R|来自源的第四物理字节|
|RGBA32|步长 4 的 BYTE B、G、R|BYTE alpha|
|RGBA64|步长 8 的 WORD B、G、R|WORD alpha|

RGB24 第四字节属于下一物理像素、行或逻辑 padding。原版从不可变源做 identity copy；它既不充当 alpha 门，也不是额外转换通道。重建省略该 identity 写入，保留所有已拥有的邻接字节。若当前选中样本位于物理局部坐标 `(255,255)`，第四字节在 tile 外，重建在访问之前拒绝完整候选。Bounds 或实际 mask 排除该样本时允许执行；仍缺失的非左上 tile 会跳过。

Raster bounds 与 coverage 使用目标局部坐标。Document bounds 按 owner layer 原点平移；子 Common 原点不增加平移。带选区的 DocumentData adapter 执行要求文档、owner、plane Common 与 raster DPI 相同，遵循[选区合同](../filter-selection-contract.md)。Bounds 与实际 mask 位在转换及第四字节访问前门控当前 RGB 样本。

## HSV 算术

数值 profile 使用 round-to-nearest binary64 运算及独立存储，遵循现有 PC53 重建合同。以下每一步算术在下一步前舍入；融合运算或代数重排可能改变最终 BYTE/WORD 结果。令 `M` 为 255 或 65,535，`V=max(R,G,B)`、`m=min(R,G,B)`、`d=V-m`。

```text
if V == m: H = 0
else if G == V:
    H = ((V-R)/d + 1)*60       if B == m
        (B-m)/d*60 + 120       otherwise
else if B == V:
    H = (V-G)/d*60 + 180       if R == m
        (R-m)/d*60 + 240       otherwise
else:
    H = (G-m)/d*60             if B == m
        (V-B)/d*60 + 300       otherwise
S = 0 if V == 0 else (V-m)/V*M
```

Hue 参数只加一次。结果大于 360 时减去 360；否则若为负则加 360。随后钳位到 `[0,359]`。恰好等于 360 时变为 359。Saturation 和 value 分别使用对应百分比 `a` 调整：

```text
adjust(x,a) = x + ((M-x)*a)*p   if a > 0
              x*(a*p + 1)      if a < 0
              x                otherwise
p = 0x1.47ae147ae147bp-7       // stored binary64 0.01
```

先计算 `m = V - (S*V)/M`，再计算 `c = V-m`。令 `ramp(base) = (c*(H-base))*u`，其中 `u = 0x1.1111111111111p-6` 是存储的 binary64 `1/60`。

|Hue|转换前的 R、G、B 输出|
|---|---|
|`H < 60`|`V, ramp(0)+m, m`|
|`H < 120`|`V-ramp(60), V, m`|
|`H < 180`|`m, V, ramp(120)+m`|
|`H < 240`|`m, V-ramp(180), V`|
|`H < 300`|`ramp(240)+m, m, V`|
|其他|`V, m, V-ramp(300)`|

最后对每个通道向零截断，保留低 BYTE 或 WORD。准入域保证浮点到 int 的转换可表示。中间没有整数 HSV 量化或 RT 舍入。全零参数仍执行转换：BYTE RGB `(108,248,192)` 变为 `(107,248,192)`；WORD RGB `(27756,63736,49344)` 变为 `(27755,63736,49344)`。用实数等价公式替换先除后乘或六个 sector 表达式会丢失这些值。

其他独立常量包括：BYTE `(64,160,78)` 使用参数 `(60,50,-25)` 得到 `(24,106,120)`；BYTE cyan 使用 hue `+180`，经过 359 钳位后得到 `(255,0,4)`。相同 hue 下的 WORD cyan 得到 `(65535,0,1092)`。

## 缺失 backing、发布与持久化

裁剪后的工作矩形非空时，原版在扫描选中样本之前，分别通过锁在原始与临时 surface 上物化缺失左上 tile。RGB24 初始化完整白色 BGR backing；RGBA32/64 初始化完整白色 RGB、alpha 为零。其他缺块保持缺失。非空矩形内的 mask 即使没有选中位，也会发布这次左上分配。

只有选中的逻辑样本参与变换。已有 backing 仅在 RGB 实际变化时复制；identity 输出保留原指针。新分配物理 padding 保持 typed clear 值。Worker 保留透明 tile 与潜在 RGB，执行期间不优化存储。

RGBA clear backing 物化而逻辑数值不变时，可以返回 `Applied` 且 `changed_pixels == 0`。RGB24 物化统计新 tile 的全部逻辑样本，因为缺失像素获得不透明白色存储。其他转换样本按存储 RGB 的差异计数，包括零 alpha 下的潜在 RGB。调用方按 `modified()` 发布，不以像素计数非零作为条件。

Bounds 裁剪后为空时，公共 no-op 策略在分配前返回 `Unchanged`。原版 worker 则先锁两个左上 tile，再在选区矩形不与 surface 相交时返回失败；binder 跳过 copyback，也不恢复原图加锁带来的分配。普通 Document driver 在正常 false 时保留该 source-lock 分配；Raster adapter 保留 core 的事务发布。

Undo/Redo 恢复完整物理 backing 与缺块拓扑。Canonical CEL/DGA 保存独立执行[native Optimize](../native-storage-contract.md)：完全透明的 RGBA tile 会移除，非空 RGB24 输出则保留完整物理字节。因此提交状态与保存状态的拓扑可能不同。

## 限制与证据

准入要求 DPI 为正且有限，尺寸为正且可转换为原始坐标，面积可以表示，tile key 在范围内，backing 字节数精确匹配。消费的 HSV 兄弟目标共同核算存储和工作量。工作量包括两倍逻辑面积、tile 访问、每个转换样本 64 单位，以及完整物理 tile 初始化或克隆。存储包括保留的源 backing、map 开销与私有 tile。验证及限制早于空 bounds 处理。

静态目标为 PaintMan 6.6.0.0 x86 与 rcwCmn 6.5.8.0。PaintMan 提供参数初始化/archive/读取 `662CE0`、`6632B0`、`6636B0`，数学 helper `662E10`、`662FE0`、`663120`，worker `663810`，binder `664380`。Worker 的 WORD 路径 `663D9E` 把原始 WORD 值与 WORD 标志传给同一组 helper；BYTE 路径 `664155` 读取存储 BGR，无条件复制第四字节。选区判断早于该路径。Binder 创建匹配的临时 surface，完整复制源，执行 worker，并在 Boolean 成功时复制回。

选定 PaintMan IDB 在 `9E6328` 为 `u` 存储 qword `0x3f91111111111111`，在 `9D41C8` 为 `p` 存储 qword `0x3f847ae147ae147b`。这些原始数值定义上文的 binary64 常量。

rcwCmn 将 RGB24 Copy 槽经 `CommonCopy` 映射到整幅 `CopyAll`，保留物理 padding 与缺块拓扑。`AutoLock`、`SetCurrentBlock`、`LockBlock` 及 24/32/64 位 `Initialize`/`ClearBlock` 定义左上 clear 值。两个原版 surface 的锁都早于 ROI 相交判断。

`tests/filter_hsv_contracts.cpp` 检查独立 BYTE/WORD 常量、六个 hue sector、严格 hue 回绕及百分比端点、零/非零 alpha、mode 4/5、精确 owned backing 和 padding、选区、缺块拓扑、物理末尾拒绝、共享限制、畸形输入、取消、分配失败、混合深度 Document 发布、回滚、真实 history 与 canonical CEL 保存重开。

```sh
cmake --build build/macos-arm64 --target paintman_filter_hsv_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_rgb24_contracts paintman_filter_auto_contrast_contracts paintman_filter_convolution_low_contracts paintman_filter_tool_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts paintman_adjust_render_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_hsv|filter|filter_selection|filter_rgb24|filter_auto_contrast|filter_convolution_low|filter_tool|document_history|native_cel_interop|adjust_render)_contracts$'
```

这些属于所述数值 profile 下的重建 core 检查与静态恢复。原版执行、任意 x87 控制状态、runtime golden、其他原版版本、UI/UX、Windows 与实体输入仍为独立证据。采样预览保留 RGBA 边界，普通命令接受使用 Document driver；本合同不增加 CLI 滤镜语法。
