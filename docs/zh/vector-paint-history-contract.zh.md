# Paint 图层历史

内部的 `vector_paint_history_detail::Edit` 为一个已绑定图层捕获并回放 typed Paint212、Select208 或 Shape 内容。它暂存拥有数据的结果及不可变 opposite item；调用者核对文档事务后再发布两者。

```cpp
static std::shared_ptr<const Edit> bind(
    const Layer&, std::optional<VectorBounds> raw_damage, Budget&);
Layer synchronize_source(const Layer&, Budget&) const;
Prepared replay(const Layer&, Budget&) const;
```

`Prepared` 包含 `layer` 和 `opposite`。`Budget` 跨调用累积存储与工作量，并携带取消 token。这些接口属于 core 的内部实现。Document Tool 浮动捕获通过持久源 manager 消费这些 item；组合行为见 [Paint 浮动捕获](floating-paint-capture-contract.zh.md)。

## 捕获与回放

缺少 damage 矩形时，捕获完整 active pools。矩形存在时，以检查过的算术在四边各扩 16 个 raw 单位。零矩形因此代表局部窗口 `{-16,-16,16,16}`。扩边后非正面积的矩形仍保留 partial item 和完整 LC 顺序，但向 owner walker 提供 null effective ROI。

局部捕获依次遍历 Border MC、Region，再按当前顺序遍历 child。MC 和 LC 对保存的缓存框使用原版四个严格比较，零缓存框也参与。Region 使用保存的 outer/hole 框及原始 span 分类。MC 深拷贝保留 SC、Vertex、Scale 和 Cross 身份；Region 拷贝保留 embedded outer、standalone hole 和 Face 引用。Paint child 按所属链顺序消费 marked Face、Gradation 和 Texture。已有的临时 `0x10000000` marker 也参与。

对独立 Vert child，重建版本捕获完整 owned topology 与 LC 列表，包括孤立 Vertex 和窗口外成员。partial clear／replay 使用同一 whole-child 范围，Border／Pure／Paint 继续使用原生 ROI。这是明确的安全修复：原生 `44E280 -> 646470` 复制 LC 引用但不激活 Vert-owned MC backing，`630FC0 -> 646370` 仅清理 LC 列表。跨 owner 的 Vertex／Model、外部邻接或 LC 成员、Region side links 和共享 CrossPoint 不进入该独立 child 范围。

局部快照是 typed packet。其引用可以指向 packet 外的记录，因此捕获不会对它执行完整 archive 编码。每个 Line child 另外保存包含窗口外成员的完整 LC 顺序。

首次回放时，item 在同一保存范围内捕获当前 opposite 状态，然后清理 receiver 的有效窗口，并按原版十二池顺序及各池 ID 升序复制所选 packet 的所有 active 记录。完整与局部 item 回放都使用这条 full body-copy 路径。所属链将恢复记录追加到 surviving 成员之后；局部回放随后恢复完整 LC 顺序。LC membership 改变或合并图无效时，发布前拒绝。

`synchronize_source` 返回 binder 同步 baseline 时对 live source marker 的修改。Full item 保留这些 marker；partial item 标记选中 Region 的引用，再通过实际 Paint child 链消费 marker。局部捕获不解释无关、未挂接的 raw material leaf。

## 源基线管理器

```cpp
static std::shared_ptr<const Manager> ensure(
    std::shared_ptr<const Manager> previous,
    const Layer&, Budget&, bool force = false,
    bool draw_mode = false, bool select_paint = false);
Bound bind(const Layer& post_transfer,
    std::optional<VectorBounds> raw_damage, Budget&) const;
Mirrored replay(const Edit&, const Layer& receiver, Budget&) const;
```

`Manager` 拥有独立于历史 item 的单一当前源绑定。`ensure` 在未强制刷新时复用同一 owner 的基线；切换 owner 或强制刷新时，通过 full typed copy 创建新 Paint 基线，在计算局部成员之前完成 low16 flag 规范化。Select208 需要显式 `select_paint` 准入，或同一 runtime owner 与 family 已启用的基线；绑定无关且不支持的源会丢弃 Paint 基线。普通 Select whole-owner 发布、capture／floating 写回及 whole-owner 回放会使可选 Paint 基线失效；下一次显式 Paint 操作从当前内容重建基线。

`bind` 先从现有基线捕获 primary，再清理基线的有效窗口，通过 binder 的完整或局部路径复制传输后的 live source。已有的局部 Gradation 和 Texture 槽位保留基线样式，仅接收更新的 Face 反向列表。`Bound` 包含历史 `edit`、已消费临时 marker 的 live `source` 和候选 `manager`；调用者随后刷新 live 指示状态。

Manager 回放返回候选 live 图层、opposite item 和 manager。仅当 receiver 是绑定 owner，且双方 child 数量和逐 index 的精确 family 相同时，才将选中的 packet 同步到基线；完整 item 的 null ROI 也参与同步。局部回放恢复双方的完整 LC 顺序，包括窗口外成员。回放其他 owner 时保留当前绑定。调用者刷新 live 文档之前，基线先接收 typed clear/copy 和所属链修改。

基线分别保存 active typed archive、child carrier、retired slot 值和 allocator 状态。未挂接的 active Loop 可以保留指向 retired MC backing 的指针，因此这个运行时表示不是完整 CEL archive。Region 空间查询解析这些保留指针，池捕获仍仅枚举 active 记录。`paint_baseline()` 提供内部检查用的 active typed 内容；`baseline_owner()` 提供 common 字段和 child 列表，其 owner `specific` 为空。Manager 将 active 与 retained slot 总数限制为 4096，并把保留存储计入同一账本。返回的 manager 和历史 item 都不可变；失败时调用者已有候选保持不变。

## 字段与所有权

复制 active Vertex 时，保留 receiver 坐标并替换邻接；新激活 Vertex 接收源坐标。endpoint 邻接保留重复及 nullable pointer node。被复制的 nullable 引用将所有负 sentinel 规范为 `-1`。Scale 位模式、Cross words、member selector 和保存的范围直接复制，不做几何归一化。MC、Face、Gradation 和 Texture flags 使用原版历史的 low16 mask。源 MC side 为空时，保留 receiver 槽位对应字段。

clear 在整个 copy 阶段保留 retired slot backing，并遵循 Region、MC、endpoint、SC/Scale 和 child 的释放顺序；full clear 保留未标记的孤立材质。H 随 receiver 的释放及固定 ID 激活演进；快照中的 wire H 不替换 receiver allocator 状态。

源 Texture image 非空时，复制创建新 image，保留 present-zero block、稀疏空洞及边缘 block 的完整 padding。它清除 image archive suffix，不运行 raster Optimize。源 image 为空时，保留目标已有 image。RCString 元数据属于 receiver；已知 leaf 和 record suffix 也保留 receiver 的值，新槽位的 suffix 为空。suffix 保留属于重建策略，与逆向闭合的原版字段合同分开。

图层和平面的 common 属性保持 live。child 重排后，回放按唯一 runtime identity 和 family 解析；owner 身份改变、child 缺失或歧义、intrusive ownership 冲突及被消费的材质链损坏，均原子拒绝。

Live 非 solid Face 颜色保存在 `Layer::runtime_vector_face_colors`。材料替换保留 receiver color，typed Face copy 则将其清零，只有 exact solid1 复制源颜色。回放同时发布 runtime map 与 owner bytes，窗口外幸存 Face 保留实时颜色。Save 保留 live map，重开清零。Clone 与持久化边界见[矢量 Airbrush Effect](vector-airbrush-effect-contract.zh.md#运行时-face-颜色)。

## 限制与验证

历史管理器按原生分段字段检查图层和平面的序列化长度。捕获和合并后的图都须通过有符号记录计数、引用和各列表剩余字节检查。存储和工作量遵循[资源计量](resource-accounting-contract.zh.md)。图像与图块布局有效时，原生通道顺序的纹理支持 1、2、8、16、24、32 和 64 位深度。

一项明确的安全修正让 surviving singleton Vertex 在逻辑 Border 列表中只出现一次。原版 `644800` 仅检查 next/previous link，会再次追加这个 singleton，产生自环及不一致 count。坐标和邻接仍使用原版复制规则。其他重复的 intrusive append 直接拒绝，不生成修复后的顺序。

这项图层局部实现将 Document 发布和选区/Float 历史组合交给调用者。Live 图层跨 item 的 inactive pool-page backing 和 LC 的 `+0x2c` runtime 字段仍未建模。Manager 基线跨调用保留 backing；返回的 live `Layer` 仍只携带 active archive 和 H，因此不能据此宣称应用层 Undo/Redo 完整对齐。

合同来自保存的 PaintMan 6.6.0.0 x86 汇编 `44ABA0`、`44DE20`、`450C30`、`450F00`、`44E280`、`44F3F0`、`630FC0`、`6331C0`、`633E60`、`644800`、`644B80`、`644D30`、`646470`、`6478B0`、`647B80` 和 `4528C0`；Texture CopyAll 来自 `rcwCmn` 的 `10555F60`。`44F3F0` 在 clear/copy 序列前额外执行 `push ebx`，改变保存字段的栈位置：mirror gate 检查的是配对 owner 标志，ROI 为空时也成立。`paintman_vector_paint_history_contracts` 检查 typed 捕获/回放、raw 字段、allocator/顺序字面量、共享端点、材质、源 marker、身份、拒绝行为、manager 复用/切换/强制刷新、基线同步、基线槽位保留及 CEL 重开。预期结果属于静态重建 oracle，不能证明原版执行、Windows、鼠标或真实数位笔行为。
