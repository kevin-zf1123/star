# 矢量颜色对象标记选区合同

```cpp
struct VectorColorPrimitiveSelection {
    VectorIndicationUpdate indications;
    RegionSelection selection;
};

bool can_select_vector_color_primitives(
    const DocumentData&, SelectionColorCommand) noexcept;
VectorColorPrimitiveSelection prepare_vector_color_primitive_selection(
    const DocumentData&, bool indication_active, const RegionSelection&,
    SelectionColorCommand, Pixel reference, bool additive_space = false,
    std::stop_token stop = {});
```

`retas/selection_color.hpp` 中的显式 worker 实现矢量 Color、NotColor、ColorAdd 和 ColorSpace 的对象标记分支。它在一个 owning 结果中准备真实 LC 成员及 Face flags、平面和 owner 汇总、全局指示状态以及选区状态。输入保持不变。Document 发布、来源仍有效的校验和历史由调用方负责。

位图分支遵循独立[合同](../vector-color-bitmap-selection-contract.md)。调用方根据应用 `VecselectType` 的 bit zero 选择分支。该 worker 直接处理对象颜色，保留在 `RegionSelection::vector_flags` 中的几何类别和 LC 模式偏好位均不参与判断。

## 准入与所有权

准入要求当前 owner 和平面可见，排除 family 含 `0x40000000` 的辅助 owner，并在 ColorSpace 中排除平面 mode four。Busy、selected 和运行时 operability 不限制该颜色生产者。Query 失败时返回不变的数据、选区和全局状态，且 `redraw == false`。

支持的 owner 包括普通 Line `0x22100000` / `0x24400000`、Temp `0x20000200`、Paint `0x21200000` 和 Select `0x20800000`。四种 Pure/Vert-Line 别名和两种 Paint Face 别名使用各自已有的类型化 archive 语法。不支持的已解码 owner/plane profile 在返回结果前拒绝。

worker 验证 archive framing、identity 和结构引用，读取当前平面的 LC 引用或第一条 Face 列表。Color 和 NotColor 不解释 Face 平面的其他材质列表。线宽、缓存边界、选中几何、Region 渲染、子 DPI 和页面尺寸均不影响颜色匹配。没有 Region 的 Face 仍可标记；没有成员的 LC 仍可计为平面命中。

## 选区状态与指示迁移

| 命令 | 选区及旧指示 |
| --- | --- |
| Color / NotColor | Replace：清除边界、原点、位图和指示缓存，保留物理载体尺寸、DPI 和矢量 flags。通过原版全局、owner、member 门控清理旧指示。 |
| ColorAdd | Add：保留完整选区和旧 primitive flags。 |
| ColorSpace | 默认 Replace；`additive_space` 选择 Add。 |

Replace 使用[全局指示清理 worker](../vector-indication-contract.md)。旧全局 flag 为假时保留孤立 primitive 标记。Add 即使本轮未命中也保留旧标记。

对每个匹配 LC，worker 将 `0x10000` OR 入其全部成员 MC，保留模型其他位，并忽略成员 selector、已有模型 flags 和 SC 数量。匹配 Face 只设置自身的 `0x10000` 位；边界 MC 及其 Line 平面汇总保留当前值。

扫描后，当前平面汇总被覆写为本轮命中布尔值。任一子汇总非零则 owner 汇总为一，包括隐藏子级。除 Replace 的门控清理外，其他 owner 保持原状态。已准入操作始终返回 `indications.active == true` 和 `redraw == true`，包括零命中和输入已激活的情况。原版 worker 返回值与该命中汇总相互独立。

## 颜色及材质谓词

LC Color 比较完整 Color64，包括 WORD alpha 为零的情况；NotColor 比较不相等。Face Color 要求 flag bit zero 且 Color64 相等。Face NotColor 包含没有该位的 Face，或颜色不同的 Face。未知奇数材质 tag 保留加载器的零 union，可与全零 reference 匹配。

ColorSpace 忽略参考色。LC 和 solid Face 谓词使用 WORD RGB，并要求 WORD alpha 非零。Gradient Face 测试原始 stop Color64，与 stop 位置、轴线和变换无关。Texture Face 通过 Get32 转换扫描已有 backing 的逻辑图像像素，因此 alpha 在截断为 byte 后测试。逻辑图像之外的物理 padding 不参与。空 gradient 或 texture 材质不产生命中。Solid、gradient、texture 按恢复出的材质优先级及加载器解释执行。

共享 YIQ 谓词、gradient framing 和 texture 转换也用于位图分支。对象选区在标记和汇总更新后结束，不执行几何重绘或尾部指示刷新。

## 资源与接入边界

候选数据、归档操作、可选的全局清除及材质扫描共同核算存储和工作量。当前图层的归档大小和子平面数必须符合字段范围。载体 mask 为共享不可变状态，无需页面 scratch。无效输入、资源失败和已观测取消在返回已准备结果前抛异常。

该 worker 提供核心操作。原版命令历史、浮动结算和应用分支分派各有独立的发布顺序；调用方必须验证来源，并一起发布数据、选区和全局状态。`Doc+284` 和应用偏好位于原版选区快照之外，遵循[选区载体合同](selection-carrier-contract.zh.md)。

## 静态证据与验证

恢复出的 PaintMan 6.6.0 worker 为 `676DB0`。静态锚点如下：

- PaintMan Win32：Replace 预清理，以及按 `VecselectType & 1` 选择分支。
- PaintMan Win32：LC 颜色比较和直接成员标记路径。
- PaintMan Win32：`59B8F0`，对每个 LC 成员 OR 或清除指示位。
- PaintMan Win32：Face 颜色和材质谓词。
- PaintMan Win32：当前平面覆写、owner 汇总、无条件全局激活和通知。

`paintman_selection_vector_primitive_contracts` 验证字面量 flags 和汇总、全部 Line 别名、Paint/Select Face 别名、alpha-zero 颜色、空成员、不可渲染元数据、孤立旧标记、state-four Add 精确保留、gradient、texture byte alpha、输入不变、分配失败和取消。共享位图颜色及全局指示套件覆盖复用的谓词和清理行为。

```sh
cmake --build build/macos-arm64 --target paintman_selection_vector_primitive_contracts paintman_selection_vector_color_contracts paintman_vector_indication_contracts -j 6
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(selection_vector_primitive|selection_vector_color|vector_indication)_contracts$'
```

证据包括原版代码静态分析和本地核心执行。原版运行时、Windows、鼠标控制及真实数位笔验证属于独立证据类别。

统一[Document颜色命令](selection-color-command-contract.zh.md)已为其认证profile接通native query/branch分派、私有发布及unpaired selection/floating历史。此显式producer仍沿既有准入和资源边界；local vector-owned结算及tool-command捕获仍独立。
