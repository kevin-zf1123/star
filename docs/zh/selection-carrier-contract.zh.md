# 选区载体与历史合同

```cpp
struct RegionSelection {
    // State, bounds, owner origin, immutable bitmap and vector indication fields.
    std::array<int, 2> carrier_size{};
    double carrier_dpi{};
};

double selection_carrier_dpi(const RegionSelection&, double document_dpi);
void Document::set_region_selection(RegionSelection);
void Document::select_region(RegionSelection, const std::string& label);
```

结构节选展示两个物理载体绑定，省略其他成员。`carrier_size` 和 `carrier_dpi` 属于选区 offscreen，与页面几何、画稿 owner DPI 和选区边界相互独立。DPI 为零表示尚待绑定的初始状态。`selection_carrier_dpi` 使用传入的文档 DPI 解析该状态，并拒绝非有限或非正的结果。显式正 DPI 优先于该参数。

`set_region_selection` 传递完整输入状态，并递增选区 generation；存在应用偏好时使用其中的矢量 flags。`select_region` 记录选区编辑，借助分组历史路径结算已有浮动内容；输入 DPI 为零时保留活动载体 DPI。输入既无位图也未显式指定载体尺寸时，还会复用活动尺寸，包括移动后扩展的载体。

## 不可变快照与重放

仅选区历史及浮动历史中的选区部分使用以下规则：

| 保存状态 | 快照 | 重放 |
| --- | --- | --- |
| Cleared | 状态零 | 清除边界、原点、位图和指示缓存；保留活动载体尺寸及 DPI。 |
| FullPlane、Rectangle、Mask | 位图绑定、边界、owner 原点、解析后的物理尺寸及实际 DPI | 恢复保存的覆盖和原点。物理尺寸相同时保留活动 DPI；重建不同尺寸的载体时使用保存的 DPI。 |
| VectorIndicated | 与其他活动状态相同的位图快照 | 恢复为 Mask，并丢弃矢量指示缓存及其原点。 |

不可变 mask 所有权保留逻辑位、present-zero 块和选区边界外未触及的存储。Lazy FullPlane 和 Rectangle 保留各自已有的覆盖语义。原版选区历史省略矢量指示缓存和应用偏好。重放采用当前应用矢量 flags；未附着应用值时采用活动选区 flags。

例如，在 72 DPI 下保存的 8 乘 8 快照，重放到 96 DPI 的 8 乘 8 活动载体时，结果为 96 DPI。同一快照重放到 10 乘 9 载体时，会重建为 72 DPI 的 8 乘 8 载体。重放 Cleared 则保留 10 乘 9 载体及其当前 DPI。

快照准备在捕获时解析活动选区的待绑定 DPI。因此，之后的文档 DPI 变化不会改变重建载体使用的保存 DPI。验证与历史分配均在选区发布前完成；失败保留活动状态和另一方向的历史栈。

成对的光栅与选区编辑采用明确的原子重放策略：两侧已准备选区均保留精确状态、缓存和 DPI。该策略属于 `commit_raster_selection`；其非空画稿快照将它与原版仅选区历史区分开。

## 生产者与已准备消费者

Mask 组合、移动、反转、形态学、颜色选区和粘贴选区保留载体 DPI。重建选区载体的几何操作使用结果文档 DPI。浮动变换重建选区位时保留原始 DPI。

已准备的矢量选区包、modal 文档 guard、Stamp、浮动变换和 Vector Brush 在检查来源是否仍有效时比较捕获的 DPI。Vector Brush 在分配 owning 文档或 mask witness 之前捕获它。准备期间仅 DPI 发生变化也会拒绝过时结果，并保留较新的活动选区。

## 边界与证据

这些 API 拥有选区状态和历史元数据。独立选区发布、未配对的仅选区回放及浮动位移回放中的选区部分，还会经 [Vector Indication Contract](../vector-indication-contract.md)重算全局指示标记，使用当前偏好和结果的 live 载体 DPI。实时浮动捕获先消费已有标记、绑定源历史，再对 remainder 刷新一次，包括空结果。Document Paint 源回放在 typed 内容和基线镜像完成后刷新；结算与其他内容历史 adapter 各自负责顺序。原始选区赋值可独立执行而不刷新标记。一般 mixed-DPI 画稿采样沿用各消费者已有的准入规则。

该字段改变 C++ 结构布局，消费者需要重新构建。CEL、DGA 和 PFF 存储格式独立于这份文档持有的运行时状态。物理载体的宽高须为正且可转换为原始坐标，像素数必须可以表示。

静态锚点确立了快照和复制行为：

- PaintMan Win32：`44A420`，活动快照保留 offscreen DPI，状态零提前返回。
- PaintMan Win32：`6159B0`，先清除再恢复、比较尺寸、按保存 DPI 重建，以及状态四归一化。
- rcwCmn Win32：`RCVOffscreen::CopyAll`，完整传递 backing，并保留目标 DPI。

`paintman_selection_carrier_contracts` 验证字面量 DPI 结果、保存的位图及原点、活动偏好、三种浮动历史模式、精确成对历史、变换传播和过时拒绝。文档几何及历史套件覆盖重建和失败原子性；Vector Brush 在实际 mask 分配时触发 DPI 变化。

```sh
cmake --build build/macos-arm64 --target paintman_selection_carrier_contracts paintman_document_geometry_contracts paintman_document_history_contracts paintman_selection_invert_contracts paintman_floating_contracts paintman_floating_transform_contracts paintman_vector_brush_stroke_contracts -j 6
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(selection_carrier|document_geometry|document_history|selection_invert|floating|floating_transform|vector_brush_stroke)_contracts$'
```

证据包括原版代码静态分析和本地核心执行。原版运行时、Windows、鼠标控制及真实数位笔验证属于独立证据类别。

[选区转图层命令](selection-layer-bridge-contract.zh.md)独立导出canonical bitmap carrier的bits和物理块presence，保留carrier DPI/raw origin；物化mask不受controller bounds裁切。它以单AddLayer追加选区层，保留live selection/floating及回放时较新selection，在全部结构准备后最终复核stop/currency。普通New Layer仍用既有插入规则，反向[图层转选区核心](layer-selection-bridge-contract.zh.md)另有live-carrier Copy1和selection-history合同，UI仍独立。

[统一颜色命令](selection-color-command-contract.zh.md)先记录旧Select，再可选raster materialization/topology与Floating(mode1)。Primitive直接发布marks，无selection geometry刷新尾；之后unpaired Select回放按当前偏好重算。Raster结算scope保留无关live indication，foreign AddLayer保留实际detached对象；local vector-owned materialization另行准入。
