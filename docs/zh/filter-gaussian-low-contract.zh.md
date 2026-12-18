# Gaussian 低位深滤镜合同

本文是[英文权威合同](../filter-gaussian-low-contract.md)的阅读译本。

## 接口与所有权

```cpp
FilterResult apply_filter(Raster&, FilterKind, const FilterSettings&,
    const FilterExecutionOptions&, std::stop_token = {});
FilterResult apply_filter_region(Raster&, FilterKind, const FilterSettings&,
    Rect, const FilterExecutionOptions& = {}, std::stop_token = {},
    const std::optional<RasterSelection>& = {});
FilterResult apply_gaussian_filter(DocumentData&, const GaussianBlurSettings&,
    const std::optional<Rect>& = {}, std::stop_token = {},
    const std::optional<RasterSelection>& = {});
```

普通 `FilterKind::GaussianBlur` 通过这些 core 入口接受 canonical 1/2/8/16/24 位。RGB24 以下色序为 0，RGB24 为 4。Worker 保留已有物理内容，并实现原版最终复制的分配 profile。[RGBA Gaussian kernel](../filter-selection-contract.md) 仍走独立路径。活动 BLUR 工具保留自己的准入、performed 结果与低位深 no-op 行为。

重建 API 接受有限的 `size_mm` 0..1000 和 `size_px` 0..20000，并验证两个字段。半径按 `use_millimeters` 取 `(resolution*size_mm)*0x1.42850a142850ap-5` 或 `size_px`。在原版 support 转换和上限截断前，有效半径要求有限且最多 `INT_MAX/2-1`。这些是现代有界 API 策略；原版对话框配置 0.1..20 mm 和 1..100 像素，registry loader 不作 clamp。半径零仍执行最终复制 profile。

Worker 保留不可变源 backing，准备私有新 tile，再一次发布。无效输入、取消、分配失败和资源拒绝保留所有输入字节及指针。`DocumentData` adapter 仅处理合格可见 raster owner 的当前可见 plane。Backing 改变时设置 `pixels_changed`，包含 `Applied/0`。其他兄弟目标不被消费。`Document::transact` 按 `modified()` 提供 history。

## 最终复制范围

Raster 工作 bounds 使用目标局部坐标。Document bounds 按 owner layer 原点平移，子 Common 原点不增加平移。`DocumentData` adapter 带选区执行要求文档、owner、plane Common 与 raster DPI 相同。Core 调用方提供菜单工作矩形；原版 carrier/page 构造见[选区合同](../filter-selection-contract.md)。

公共入口先将工作 bounds 裁到目标。裁剪后为空时，在分配前返回 `Unchanged`。非空半开矩形 `[L,T,R,B)` 的原版最终复制范围为：

```text
floor256(v) = floor(v/256)*256
ceil256(v)  = ceil(v/256)*256
C = [floor256(L)-256, floor256(T)-256,
     ceil256(R),     ceil256(B)] intersect [0,W) x [0,H)
```

Margin 只在左侧和上侧增加一个 tile。半径、alpha、opacity mode 4/5 和实际选区 mask 位不改变低位深 copyback。Mask 洞、零 mask 和 mask extent 因而不限制 backing 分配。已有样本、原始 2 位 code 1 与物理 padding 保持逐字节 identity，已有 backing 指针保留。RGB24 没有第四字节样本访问，可处理最后物理样本。

|深度|最终复制物化的缺块|
|---|---|
|1/2/8|与 `C` 相交的部分页面边缘 tile：`W%256 != 0` 时的右列，或 `H%256 != 0` 时的底行|
|16/24|与 `C` 相交的全部 tile|
|1/2 额外尾块|`W%256 != 0`、`C.right == W` 且 `C.bottom < H` 时的 tile `(W/256,C.bottom/256)`|

位压缩尾块来自最后复制行之后的普通 `NextY`。右边缘 piece 不足一个字节时仍走该路径。已有尾块 backing 保留，不清零或写像素。Copy8 每行独立移动游标，不产生该尾块。

新完整物理 backing 在 1/2/8/16 位全部为零，在 24 位全部为 255。全缺失的 769 乘 769 源、工作 bounds `{768,300,1,1}` 对应 `C=[512,0,769,512]`：

```text
1/2:   {(3,0),(3,1),(3,2)}
8:     {(3,0),(3,1)}
16/24: {(2,0),(3,0),(2,1),(3,1)}
```

零 mask 或 mode 4/5 也得到这些集合。全缺失 512 乘 512 raster 的整幅执行在 1/2/8 位不分配块，在 16/24 位分配全部四块。原版可以在无存储变化时返回成功，core 此时报告 `Unchanged`。

## 发布、限制与证据

新增任意 backing 返回 `Applied`。全零低深度的 `changed_pixels` 为零。RGB24 统计每个新不透明白 tile 的逻辑面积，包括工作 bounds 外的像素。该计数是重建约定，原版入口返回 Boolean。执行保留 backing。Undo/Redo 恢复完整拓扑；canonical CEL/DGA 保存独立应用[native Optimize](../native-storage-contract.md)，移除全零 coverage backing，保留白 RGB24。

准入要求 DPI 为正且有限，尺寸为正且可转换为原始坐标，面积可以表示，tile key 在范围内，backing 字节数精确匹配。验证先于空 bounds 处理。每次请求累计核算存储和工作量。工作量覆盖验证、复制范围 tile 访问及每个新 tile 65,536 单位；存储覆盖保留 backing、map 开销和新完整 tile。Worker 直接计算可观察的最终 backing，不分配原版被丢弃的卷积 scratch。这些限制与原子失败行为是重建策略。

静态目标为 PaintMan 6.6.0.0 x86 与 rcwCmn 6.5.8.0。PaintMan 将命令 40109 和 repeat 13A2 路由到构造 `658F80`、执行 `65C0A0`、初始化 `658650`、两遍 `65A590`/`659120` 及 copyback `6583B0`。构造的 padding 为 256，alternate-pass 标志为零。初始化将原始数据复制到 `this+2C`；低深度卷积写入另一个 scratch，保留最终复制源。`6583B0` 从其 `(256,256)` 以 mode 1 复制到上方单侧扩展范围。

原版 state 0 使用由 `455CD0`、`61F770` 映射的 carrier plane-0 矩形；state 1/2/3/4 将其与 stored bbox 加 selection-origin 减 owner-origin 的结果相交。State 3/4 选择 mask 分支，该分支不门控低深度最终 Copy。非零 state 的空交集在初始化前返回 false。正常执行尾部忽略 lower Boolean 并返回 true。Core 保留显式工作 bounds、同 DPI 选区准入、原子发布及目标交集为空时 no-op 的策略。

rcwCmn 定义 Copy1/2/8 对完整缺块的跳过和部分边缘清块、CommonCopy16/24 的 mode-1 缺块分配，以及 Copy1 的 `10571DD4` 和 Copy2 的 `105728EB` 末尾 `NextY`。Typed `ClearBlock` 提供完整新 tile 值。Scratch 准备只读源；scratch 游标移动不分配原始左上 backing。

`tests/filter_gaussian_low_contracts.cpp` 覆盖独立复制范围常量、零及大半径、模式与 mask、部分 bit 宽度、原始已有字节和 padding、RGB24 最后样本、畸形输入、限额、取消、分配失败、Document 当前 plane 发布、BLUR 隔离、history 与 canonical CEL 保存重开。

```sh
cmake --build build/macos-arm64 --target paintman_filter_gaussian_low_contracts paintman_filter_contracts paintman_filter_selection_contracts paintman_filter_tool_contracts paintman_filter_unsharp_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_gaussian_low|filter|filter_selection|filter_tool|filter_unsharp|document_history|native_cel_interop)_contracts$'
```

本合同覆盖 core 执行与静态恢复。[普通 Gaussian Document driver](../filter-gaussian-document-contract.md) 支持七种深度、原版 marked 遍历、带选区 mixed DPI、特殊 state0 复制 bounds 和普通/cached typed history。`DocumentData` adapter 保留显式 bounds/current-plane 策略。采样预览、非 canonical clear 值与原版 runtime 像素是独立能力。其他原版版本、Windows 和实体输入仍未验证。
