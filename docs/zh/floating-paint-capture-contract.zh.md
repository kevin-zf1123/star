# Paint 浮动捕获

`prepare_live_floating_capture` 暂存 Paint212 源切除，并返回浮动内容与源历史范围。源绑定、worker 成功、payload 范围及 indication 重绘分别报告。

```cpp
struct FloatingPaintSourceHistory {
    std::size_t layer;
    std::optional<VectorBounds> raw_damage;
};
```

`FloatingCapture::paint_source_history` 按源顺序为每个已准入的 Paint212 owner 保存一个描述符。`layer` 指向输入文档的图层集合。描述符属于本次捕获结果；跨拓扑变化使用前，调用者必须解析对象身份。

## 源绑定与 damage

Paint 源绑定先检查 owner 可见、选中和可操作，然后才检查类别、子平面资格及 worker 成功。因此，即使没有 worker 执行或没有浮动 payload，已准入 owner 仍保留描述符。Select208 owner 使用独立准入路径。

Manager 的源绑定早于 Paint 内容历史前导。通过外层 family/空间门控的每个 owner 都能切换 manager，包括没有指示标记、不生成内容 item 的 Paint owner。Paint 内容历史准入要求 bitmap 模式有活动选区，或 vector 模式下 owner 带指示标记。

启用类别时，即使符合资格的 child map 为空，Paint owner worker 仍执行。Face bitmap capture 仍转换实际选择几何；当所有 child 均隐藏或未选中，或者 owner 没有 child 时，仍可能改变源拓扑、high-water 值和历史 damage。

`raw_damage` 是原版源 context `+0x78` 累积的 owner 局部 raw16 矩形。FullPlane 保存 `nullopt`；其他选择状态保存矩形，包括 `{0,0,0,0}`。历史 binder 对非空指针矩形的四边各扩 16 个 raw 单位，因此零矩形代表局部窗口 `{-16,-16,16,16}`。捕获描述符保存扩边前的矩形。

累积器合并下列源操作产生的正面积矩形：

- Face 选择 converter 的实际结果，包括拓扑修复和 exterior 合并。
- combined capture 的原始 LC 缓存框及每个替代 run 缓存框。
- 实际 Face 删除保存的 embedded outer 范围。
- Pure capture 已准入的原始 LC，以及所选分支生成的替代 run 缓存框。
- 源的最终 Region materializer。

选择范围、owner 原点、payload conversion damage 及 `+0x68` 显示累积器分别拥有自己的语义。converter-only 操作可以不返回浮动 payload，同时保留非零源 damage 与已变化的池 high-water 值。

## Pure-only 捕获

非 FullPlane、启用 Pure 类别且关闭 Face 类别时，捕获使用有序 LC collector 和 Line-to-Paint converter。整个过程共享一个源 context，并执行一次最终源 Region materialization。

| 选择 flags | 已准入的源 LC | 捕获内容 |
| --- | --- | --- |
| 设置 `0x1` | 空间 Line 谓词 | 点选 run |
| 清除 `0x1`，清除 `0x10` | 含有 marked MC | 完整 LC，包含 unmarked 成员 |
| 清除 `0x1`，设置 `0x10` | 含有 marked MC | marked MC run |

空间捕获在完整查询与修改遍历期间拥有冻结的 raster mask。它保留已有 primitive mark；最终 indication refresh 单独负责 mark 更新。

marked trim 将首个 run 追加到 child 尾部，后续 run 插在原 LC 前面。selected 与 retained run 均保留原 MC 身份和成员 selector。每个 transition 对 incoming member 更新 endpoint。collector 按创建顺序记录 selected run；源历史 damage 包含每个新 run 的缓存框。

payload converter 执行有方向的新对象复制、求交、Region conversion、修复及 exterior 合并。conversion 结束后，捕获按 collector 顺序软释放 selected 源 LC：清除 MC 到 LC 的反向引用和 pointer-node 成员，移出 LC 所属链并释放槽。源 MC、SC、Vertex 和 side ownership 保留给最终 materializer。实际分配与释放决定 live high-water 值。

完整 LC 的 marked capture 从已保存的原 LC 矩形开始累积源 damage。payload 重算后的缓存框可以超出该范围，而不扩大源历史范围。

## Document 捕获历史

`Document::begin_floating_selection_move` 按原版顺序组成一个 Tool 历史组：Select、按 owner/child 顺序排列的源内容 item、可选的 Floating 捕获 item。Undo 先清 Float，再逆序恢复源 item，最后恢复 Select。即使 worker 不返回 payload，Paint item 仍会绑定。已有 Float 则记录 Select 和位移历史，并共享不可变内容。

Paint 源使用持久的 [Paint 图层历史](vector-paint-history-contract.zh.md) manager。内部 transfer 步骤将有序 owner 访问与 Paint 内容描述符分开返回；绑定在单次 indication 尾刷之前消费源 marker。复制 Layer 可以产生重复的重建 runtime identity，因此 Document 另外绑定当前 owner 槽位和 identity layout。复制出的独立 owner 各自保留 primary；拓扑操作重映射已绑定槽位。

普通 32/64 位 raster 源为每个已准入 child 记录一个 typed ROI item。非 FullPlane ROI 先将文档选择坐标转换为 owner 局部坐标，再按 child/owner DPI 比例缩放并向零截断，最后裁到 child image。FullPlane 使用完整 image。其他 raster 深度和非 Paint vector/extension 源保留作用于相应 owner 或 child 的 scoped storage 历史；common 属性和当前选择保持 live。

捕获与递归回放共享有界存储/工作量账本。捕获在发布前准备源修改、Float 验证及独立的历史目标容器。单独冻结的 mask 检查重入变更，选择历史则保留不可变 mask 引用。与 manager 配合使用的旧式历史节点在准备回放前整体移入不可变单项组，分配回调改变 live 历史时，候选的源节点仍保持有效。无历史存储发布中的 manager 准备保留同 owner 的选择接管，并拒绝 owner 或内容 generation 改变。

## 边界与检查

Document Tool 捕获路径将 Paint 描述符作为 same-ID typed snapshot 消费。Command 捕获、结算、非 Paint typed vector 历史、低深度 typed ROI 历史、live 图层跨 item 的 inactive backing 及 LC runtime 字段各自保留独立实现边界。Scoped storage 历史和 focused 重建测试不能证明应用层 Undo/Redo 完整对齐。

`Document` 和 `FloatingCapture` 的 C++ 布局包含 session/history 字段，调用方必须重编和重新链接。CEL 存储语法不变。

原版合同来自保存的 PaintMan 6.6.0.0 x86 汇编：`568D30`、`61C430`、`61CAE0`、`672300/673750`、`449570`、`61F770`、`5DB770`、`5DB0D0`、`5DA9F0`、`5D7E90`、`5D85B0`、`5D7160`、`5DA0B0` 和 `450C30`。`paintman_floating_paint_capture_contracts` 检查 raw damage、整层/零矩形绑定、返回 false 的 conversion、完整/点选/trim Pure capture、有方向的成员顺序、稀疏 LC 身份与 high-water 行为、输入不可变、Document 混合源回放、复制身份、manager 生命周期、mixed-DPI raster ROI、分配失败/重入及 CEL 重开。其字面量是静态重建 oracle。这些检查不包含原版执行、其他原版版本、Windows、鼠标控制或真实数位笔验证。
