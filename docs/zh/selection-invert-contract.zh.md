# 选区反转合同

```cpp
RegionSelection invert_selection(const RegionSelection& current,
    int page_width, int page_height);
bool Document::invert_region_selection(const std::string& label);
```

`Document::invert_region_selection` 实现 `EDIT_SELECTINVERT` 的核心命令。活动选区即可准入，与当前画稿图层或平面无关。已清除选区返回 `false` 并保留历史。已准入命令返回 `true`，记录一个选区编辑项，包括结果物理位未改变的情况。

## 载体操作

helper 在载体坐标中读取不可变选区存储。原点为 `(ox, oy)`、页面尺寸为 `(W, H)` 时，载体坐标中的页面矩形为 `P = {-ox, -oy, W, H}`。存储的选区边界为 `B`。

| 输入状态 | 结果 |
| --- | --- |
| Cleared | 直接 worker 的回退：FullPlane、页面边界、零原点，在保留载体内物化页面位。Document 公共准入排除此输入。 |
| FullPlane | Cleared，边界和原点归零，清空 backing 与指示缓存，保留载体尺寸和矢量 flags。 |
| Rectangle | 使用已有物理 backing；lazy 矩形则在载体内物化 `B`。 |
| Mask / VectorIndicated | 使用已有物理 backing；缺失 backing 时拒绝。 |

对 Rectangle、Mask 和 VectorIndicated，helper 复制完整物理 mask，翻转 `P` 与载体交集中的每一位，再优化访问过的物理块。优化检查每个已触及块的完整逻辑区域，释放全零块。

随后按左、上、右、下顺序清理旧边界可能超出页面的四条 strip：

| 条件 | strip 边界 `(left, top, right, bottom)` |
| --- | --- |
| `B.left < P.left` | `(B.left, B.top, P.left, B.bottom)` |
| `B.top < P.top` | `(B.left, B.top, B.right, P.top)` |
| `B.right > P.right` | `(P.right, B.top, B.right, B.bottom)` |
| `B.bottom > P.bottom` | `(B.left, P.bottom, B.right, B.bottom)` |

strip 清理跳过缺失块。完整 nominal 256 乘 256 tile 被释放；部分覆盖的 tile 即使剩余位全零也保留分配。比较使用原始 strip 边界：仅覆盖较小的载体逻辑边缘时按部分覆盖处理；strip 延伸覆盖完整 nominal tile 时仍释放该块。strip 清理后不再优化。

`B` 的四边均严格位于 `P` 内时，结果直接保留 `P` 作为逻辑边界，包括 `P` 超出物理存储的情况。否则从完整载体的已选位 extent 计算边界；扫描包含 `B`、`P` 之外的 stray bits。extent 为空则产生 Cleared。非空结果为 Mask，保留原点、载体尺寸和矢量 flags。VectorIndicated 还会清除指示缓存及其原点。

## 发布与历史

Document adapter 使用 `edit_region_selection`，在已结算画稿上计算候选。已有浮动内容与新选区作为一个历史项发布。Undo 恢复待结算的浮动内容和此前不可变选区快照；Redo 重做结算与反转。共享选区与浮动历史将保存的 VectorIndicated 状态重放为 Mask，并丢弃其指示缓存。载体尺寸与 DPI 遵循[选区载体合同](selection-carrier-contract.zh.md)。

仅选区编辑保留普通画稿和 dirty 状态。独立命令的共享发布与未配对的选区回放可按[矢量指示合同](vector-indication-contract.zh.md)更新持久化的矢量指示字段。候选验证或分配失败保留活动画稿、选区、浮动内容和已有 Redo。helper 在发布前拒绝无效状态、负边界尺寸、有符号坐标溢出、mask 尺寸不匹配和 Mask/VectorIndicated backing 缺失。遮罩尺寸须能转换为原始坐标，存储大小须可表示。

## 静态来源与验证

恢复来源为 PaintMan 6.6.0。公共命令映射到 local command 7，query 检查选区状态非零。worker 为 `sub_675440`，位反转位于 `sub_5E6ED0`，状态迁移位于 `sub_6156B0`、`sub_615740` 和 `sub_615790`。

静态锚点：

- PaintMan Win32：完整反转 worker。
- PaintMan Win32：翻转、块枚举与优化。
- PaintMan Win32：清除、状态更新与 FullPlane 迁移。
- rcwCmn Win32：`RCVOffscreen::ClrRect` 与 nominal tile 所有权。

`paintman_selection_invert_contracts` 验证字面量物理位、平移页面覆盖、严格边界分支、stray bits、块存在性、指示缓存、无活动目标、内容 dirty、精确 CEL 保留、浮动内容分组历史及失败原子性。既有 selection 与 floating 合同测试覆盖共享发布机制。

```sh
cmake --build build/macos-arm64 --target paintman_selection_invert_contracts paintman_selection_contracts paintman_floating_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(selection_invert|selection|floating)_contracts$'
```

实现提供核心 C++ 入口。菜单接线和 UI/UX 不在本合同范围内。验证采用本地核心执行与原版代码静态分析；原版运行时像素比较、Windows、鼠标控制和真实数位笔验证属于独立证据类别。


生产菜单、常驻剪贴板偏好与 ConvertPaste 接线见[选择与剪贴板工作流](selection-clipboard-workflow-contract.zh.md)。
