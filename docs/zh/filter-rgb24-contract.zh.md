# RGB24 表型滤镜合同

本文是[英文权威合同](../filter-rgb24-contract.md)的阅读译本。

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

这些公共 core 入口对 Contrast、Level 和 ToneCurve 接受 canonical RGB24（`depth == 24`、`color_order == 4`）。整幅 Document 重载调用同一 Document 入口。参数沿用现有公开类型与验证。Contrast 的 RGB 共用一张 BYTE 表；Level 与 ToneCurve 组合为 `master[channel[i]]`。共享数值构造器见[Adjust 合同](../adjust-render-contract.md#table-construction)。ToneCurve按[ToneCurve合同](../filter-tone-curve-document-contract.md#tables-and-numerical-sampling)接受最多十点的载入Bezier记录。

每个请求保留不可变源 backing，在私有 COW tile 中写入。`DocumentData` 成功后一次发布全部消费目标，并设置 `Plane::pixels_changed`。拒绝、分配失败或取消时，完整输入对象与其 backing 指针保持不变。`Document::transact` 提供历史；`DocumentData` 滤镜入口本身只修改参数对象。

## 物理布局与写入

```cpp
const auto offset = (local_y * 256 + local_x) * 3;
// p points into one complete 256 * 256 * 3 byte tile.
auto* p = tile.data() + offset;
```

每个已分配 tile 的物理行长为 768 字节，各样本依次存 B、G、R。原版 worker 还访问 `p[3]`：下一个物理样本的 B 字节，或下一物理行的首个 B 字节。它可能位于逻辑图像外的 padding。plane 固定 RGB 不替换存储 RGB。

|执行上下文|所选样本的操作|
|---|---|
|普通，包括 plane mode 5|`p[3] != 0` 时，写 `p[2] = red[p[2]]`、`p[1] = green[p[1]]`、`p[0] = blue[p[0]]`|
|`coverage_only`，plane mode 4|写 `p[3] = red[p[3]]`|

Mode 5 使用第四字节门控，不额外检查白键。Mode 4 可修改下一逻辑像素，即使该邻点未被选中。普通的“完整结果加选中像素 copyback”会丢失这一行为，因此 RGB24 使用专用 kernel。

两像素行的物理字节为 `10,20,30,0,50,60,255`，red/green/blue 表分别为常量 11/22/33 时：

|操作|结果的七个物理字节|
|---|---|
|普通整行|`10,20,30,33,22,11,255`|
|Mode 4 整行|`10,20,30,11,50,60,11`|
|Mode 4 只选像素 0|`10,20,30,11,50,60,255`|
|Mode 4 只选像素 1|`10,20,30,0,50,60,11`|

`changed_pixels` 统计 RGB 值不同的逻辑样本，包含在选区外被改变的邻点。分配缺失白 tile 会让其中全部逻辑像素从缺失变为存在。仅 padding 变化时返回 `Applied`，逻辑像素变化数为零。调用方按 `FilterResult::modified()` 发布。

## 选区与缺失 tile

Raster bounds 与 coverage 使用目标局部坐标。Document bounds 按 owner layer 原点平移；子 Common 原点不增加平移。带选区的 `DocumentData` adapter 执行要求文档、owner、plane Common 与 raster DPI 相同，沿用[选区合同](../filter-selection-contract.md)。

Bounds 与 mask 位先对当前样本门控，再访问第四字节。裁剪后为空的 bounds 返回 `Unchanged`。非空矩形内的 mask 即使没有选中位，仍参与下列缺块行为。

|源 tile 与上下文|操作|
|---|---|
|缺失，普通|保持缺失|
|缺失，整幅 mode 4，`red[0] == 0`|保持缺失|
|缺失，整幅 mode 4，`red[0] > 0`|通过 RGB24 RectFill profile 分配完整白 tile，该 tile 跳过逐像素映射|
|缺失，带选区 mode 4|逐样本选区判断之前先分配白块，覆盖每个逻辑 surface tile，包括选区外的 tile|
|存在|按物理 tile/行顺序访问逻辑样本，应用选区门和对应表操作|

Kernel 保留白 tile 与 padding。Canonical CEL/DGA 保存独立执行[storage Optimize 合同](../native-storage-contract.md)；保留 tile 的完整物理字节不变。Undo/Redo 恢复包括 padding 在内的物理字节。

## 限制与原版边界

重建要求 DPI 为正且有限，尺寸为正且可转换为原始坐标，面积可以表示，tile key 在范围内，tile 字节数精确匹配。分配前检查工作量和存储计数是否溢出。工作量包括两倍逻辑面积、tile 访问和有界构表；存储包括保留的源 backing、tile map 副本、候选 tile backing 与曲线 scratch。同一 Document 请求的 RGB24 兄弟目标共用累积计数。详见[资源核算](resource-accounting-contract.zh.md)。

物理局部坐标 `(255,255)` 的 `p[3]` 在 tile 外。选区允许该访问时，重建在解引用前拒绝完整候选。Mask 排除该点时可以执行；整幅缺块 RectFill 快路也不访问该字节。不为原版无所有权的读写虚构像素值。

原版共享 worker 在进入 BYTE/WORD 分支之前拒绝 1/2/8/16 位。这三种滤镜保留拒绝，不把目标转换为 RGBA。[AutoContrast](../filter-auto-contrast-contract.md) 有独立的 RGB24 统计与物化 profile；四种[固定卷积预设](../filter-convolution-low-contract.md)保留 RGB24 identity copyback 与左上分配。[HSV](../filter-hsv-contract.md) 转换 RGB 时不按第四字节门控，并保留其 identity copy。[Unsharp](../filter-unsharp-contract.md) 通过整面 CopyAll 与 typed 左上分配保留 RGB24，没有第四字节访问。普通 [Gaussian](../filter-gaussian-low-contract.md) 保留 RGB24，并在取整到 tile 的最终复制范围内分配白 backing。[ColorBalance](../filter-color-balance-contract.md) 应用 BYTE gamma 转换，不按 alpha/mode 门控，并保留左上物化和第四字节 identity copy。其他 RGB24 滤镜与带选区的 mixed-DPI 映射不属于本 profile。现有菜单准入和 FilterDialog 采样预览仍保留 RGBA 目标边界；本合同覆盖 core 调用与 Document 事务。UI/UX 与新增 CLI 滤镜语法为独立接口。

`DocumentData` adapter 保留其目标策略：mode 4 处理当前 plane，其余模式消费可见 raster 兄弟目标，完整请求原子发布。原版 driver 普通执行（`arg_4 == 0`）检查 owner 的选中、可见与 operable 标志以及选中可见兄弟目标；非零参数绕过选中门。较晚目标失败时只恢复该失败 plane。原版 worker 在无变化扫描后也返回成功 Boolean；公共 core API 保留 `Unchanged` 无变化结果。

普通 [Contrast](../filter-contrast-document-contract.md)、[Level](../filter-level-document-contract.md) 和 [ToneCurve](../filter-tone-curve-document-contract.md) Document driver 独立实现原版入口00物化、逆向 Common-DPI 选区门控、marked 遍历、normal-false 恢复及 typed 普通/cached history。其 raster 命令路径接受 RGB24。[普通AutoContrast文档驱动](../filter-auto-contrast-document-contract.md)共享最终选区与history，但在最终应用前从完整源统计构表。Raster/DocumentData adapter 和采样预览保留上述策略。

## 静态来源与行为检查

静态目标为 PaintMan 6.6.0.0 x86 与 rcwCmn 6.5.8.0。保存的 PaintMan 中，binder `65DE60`、`664A40`、`66A6F0` 调用备份 `653F00`、共享 worker `654220` 与恢复 `653F80`。Worker 在入口 `654220` 判断深度，BYTE 步长位于 `65487F`，缺块分支位于 `6548AF–654944`；选区判断先于 `654B44`；mode 4 写入位于 `654B44–654B72`，普通门控和 BGR 写入位于 `654B74–654BDC`。Driver `651960` 定义目标遍历。Runtime ASM 提供 RGB24 块分配、清白与 RectFill 行为。

`tests/filter_rgb24_contracts.cpp` 检查独立原始字节常量、三种 kind、mode 5、带洞和空 coverage、跨行写入、缺块拓扑、仅 padding 发布、平移的 Document bounds、多兄弟目标、累积限制、畸形输入、取消、分配失败、真实 Document Undo/Redo 与 canonical CEL 保存重开。

```sh
cmake --build build/macos-arm64 --target paintman_filter_rgb24_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_tool_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts paintman_adjust_render_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_rgb24|filter|filter_selection|filter_tool|document_history|native_cel_interop|adjust_render)_contracts$'
```

这些检查证明重建 core 与静态恢复的对应行为。原版 runtime 像素、x87 位级一致、其他原版版本、UI 执行、Windows 和实体输入仍未验证。
