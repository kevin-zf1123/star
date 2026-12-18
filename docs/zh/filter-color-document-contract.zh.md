# HSV、ColorBalance 与 Unsharp Document 驱动

本文是[英文权威合同](../filter-color-document-contract.md)的阅读译本。

## 接口与所有权

```cpp
FilterDriverResult Document::apply_hsv_filter(const HsvSettings&,
    std::stop_token = {}, const std::string& label = "HSV");
FilterDriverResult Document::apply_color_balance_filter(const ColorBalanceSettings&,
    std::stop_token = {}, const std::string& label = "Color balance");
FilterDriverResult Document::apply_unsharp_filter(const UnsharpMaskSettings&,
    std::stop_token = {}, const std::string& label = "Unsharp mask");
```

这些方法使用[共享捕获与 typed history 协议](../filter-gaussian-document-contract.md)。`capture_filter_preview(kind)` 冻结画稿和原始选区 carrier，`run(settings,cached)` 私有计算，`commit_filter_preview` 只接受来自同一未变 Document 的未消费捕获。调用方串行访问，在接受前等待 worker 完成，并保持 Document 存活。Direct 入口在捕获可能分配之前复制标量参数。

Apply query 接受可见 owner，family 为 `10000100`、`10000400`、`11000800`、`11001000` 或 `18004000`，要求 current child 有效，且至少一个 marked、可见、operable child。允许 current mode4。Raster 执行仅接受除 `10000400` 外的四种 family。该剩余 family 和 Dust secondary family 的 Setup 仅设置参数；它们的命令 Apply/repeat 不执行 raster。Raster API 对 settings-only owner 原子拒绝。HSV 与 ColorBalance 的 Setup query 无条件成立；Unsharp 使用共享普通 query。

普通执行在选区为 cleared 时绑定每个 child 的整页。其他选区状态使用 child0 映射并裁剪公共窗口：结果非空才绑定全部 children，包括逐 child 裁剪后窗口为空的 child；结果为空则完全跳过绑定。Cached 计算不执行预绑定。Owner marked、可见且 operable 时，mode4 只执行可见 current child，即使该 child unmarked 或 busy；其他模式按保存顺序访问可见 marked children，不逐 child 检查 operability。遇首个 false 停止后续 child。Common/raster 的宽高与深度相符；owner Common、child Common、raster 和 selection-carrier DPI 可不同，但均为正且有限。

## 临时输出与正常结果

各原版 wrapper 把完整 source 复制到实际深度、宽高和 raster DPI 相同的临时图。整页 CopyAll 保留全部 present 物理块、padding 与缺块拓扑。计算成功后把 temp 复制回 source；正常 false 保留 source 锁已建立的 backing。

|Worker|低深度行为|最终选区矩形为空之前|正常成功|
|---|---|---|---|
|HSV、ColorBalance|Depth1/2/8/16在两次入口锁前返回false|Depth24/32/64先锁两个 `(0,0)` tile，再返回false|原 backing 加 `(0,0)`，其他缺块保持缺失|
|Unsharp|Depth1/2/8/16/24在矩形检查后走成功identity|七种深度都先锁两个 `(0,0)` tile，再返回false|低深度仅保留入口分配；RGBA还物化实际选中输出 tile|

新 backing 在 RGB24 以下全零，24位全白 BGR，32/64位为白色 RGB、零 alpha。已有 padding 不变。正常 false 保留前序成功 sibling 和当前 child 的 source 入口分配。Unsharp 成功后的 temp CopyAll 会删除仅因源邻域读取而物化的 halo；不可变 typed-default 采样给出相同最终数值与拓扑。

HSV 使用[六 sector 算术](../filter-hsv-contract.md)，ColorBalance 使用[倒数与 gamma 算术](../filter-color-balance-contract.md)，Unsharp 使用[BYTE 邻域和 WORD 中心/点数算术](../filter-unsharp-contract.md)。三者转换 alpha0 下的隐藏 RGB，并保留 alpha。Mode4 改变目标遍历，不改变这些 RGB 公式；mode5 不增加白键。HSV/ColorBalance 在64位消费完整 WORD。Unsharp range 是整数源像素半径，不按 DPI 换算。

HSV/ColorBalance 的 RGB24 路径保留来自不可变源的第四字节 identity copy。实际命中的物理末样本若第四字节越过 tile，则现代策略原子拒绝完整候选。Unsharp RGB24 为完整复制 identity，不访问该第四字节。

## 选区几何

入口锁之后，state2–4 形成未缩放矩形：

```text
delta = selection.origin - owner.origin
R = intersect(storedBounds + delta, actualRasterPage)
q = trunc_toward_zero(pixel * owner.CommonDPI / child.CommonDPI)
```

R 为空返回正常 false。否则 RGBA/color 循环扫描整页，以 `q in R` 判断中心。State3/4 另读原始 carrier 的实际 `q-delta` bit。Raster DPI、carrier DPI 和 child origin 不增加比例或平移。State0/1 忽略存储矩形与 mask。非空 R 即使没有命中 mask bit 也仍成功。Unsharp 低深度 identity 分支检查 R，但不消费逐像素映射。

Owner DPI100、child Common DPI200、原始 R=`[1,2)×[0,1)` 时，target 列2和3命中。把 target 循环直接裁到原始 R 会丢失这两个中心。源邻域和存储源通道独立于选区。

## 历史、错误与限制

普通预绑定以 child0 Common DPI 映射一次存储选区窗口，再逐 child 裁剪。Cached 接受映射每个 child 自己的窗口并跳过空交集。这些窗口不同于 worker 的 inverse point predicate。回放仅改变记录窗口；窗口外的 source 入口分配可在 Undo 后保留。原版 raster dirty latch 由 Save 清零。

正常 Skipped/WorkerFailed 不增加 history，保留 Redo、完成的写入与预绑定 dirty。因此空 binding 的 source 入口分配可与 clean 文档、WorkerFailed 同时存在。成功 worker 即使 identity 或零 changed pixels 也记录 Applied history。Cached 正常 false 仍 ready，并以1219接受 typed history；preview-disabled 接受保留普通状态策略。副本共用接受 token，成功接受消费它。

捕获、候选、计算和 history 共同核算存储和工作量。Native 低深度 false 与空矩形 false 仅对实际执行阶段计费，不计未访问的整页 RGB 扫描。无效参数/存储、不安全物理访问、坐标溢出、分配失败、取消、预算耗尽与 stale 接受保留全部 live 文档和 history。这些原子错误不同于原版正常 false。Raster/DocumentData region adapter 保留独立的同 DPI 策略与空 bounds 提前 no-op。

## 静态证据与检查

目标为 PaintMan6.6.0.0 x86 与 rcwCmn6.5.8.0。PaintMan 的 HSV `664380/663810` 位于1015300–1016534，ColorBalance `65D450/65C9A0` 位于1002717–1003895，Unsharp `66CE80/655E90` 位于1030036–1030127与991304–992321，inverse mapping `61F920` 位于899206–899265。HSV/ColorBalance Apply query 遵循990082–990101的 A5-only `6554A8` 指令；analysis locator 中较宽的 A-or-B 描述不定义该分支。`651960`、`6540D0`、`449720`、`449570` 定义遍历及普通/cached history。rcwCmn 的171231–171278 CopyAll 定义精确 backing 恢复/发布。

`filter_hsv_document_contracts.cpp` 与 `filter_color_document_contracts.cpp` 检查独立 BYTE/WORD 常量、低深度与空矩形结果、大稀疏页失败顺序、inverse-DPI 原始 mask、alpha0/mode、稀疏 backing/padding、marked 遍历、普通/cached 回放窗口、共享 token、stale、分配拒绝和取消。现有数值测试独立检查 Raster adapter。MainWindow 现有 Apply/Setup/repeat 后端使用这些 Document driver；采样视觉预览保留独立 adapter profile。原版 runtime 像素、任意 x87/CRT 边界、其他版本、UI/UX、Windows 与实体输入不在本证据内。
