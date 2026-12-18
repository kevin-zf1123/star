# 选区扩张与收缩

```cpp
enum class SelectionMorphology { Expand, Shrink };
int selection_morphology_radius(double millimeters, double carrier_dpi);
RegionSelection morph_selection(const RegionSelection&, int page_width,
    int page_height, SelectionMorphology, int radius_px,
    std::stop_token stop = {});
bool Document::morph_region_selection(SelectionMorphology, int radius_px,
    const std::string& label, std::stop_token stop = {});
```

这些核心入口实现独立的 `SELECT_EXPAND` 和 `SELECT_SHRINK`。Rectangle、Mask 和 VectorIndicated 可准入，与活动画稿目标无关。Cleared 和 FullPlane 从 helper 原样返回；Document adapter 返回 `false`，不记录历史。每次准入命令记录一个选区编辑项，包括零半径和位结果不变的情况。

## 半径与工作边界

运算接受已解析的非负整数半径。毫米换算使用显式的选区载体 DPI：

```text
radius = rtDouble2Int(millimeters * carrier_dpi * 0.03937007874015748)
```

换算保留 binary64 运算顺序和原版量化 tie 规则。`72 DPI` 下的 `0.1 mm` 解析为零。调用方从[选区载体绑定](selection-carrier-contract.zh.md)取得已解析的 DPI 并传入。独立距离设置属于 `Data/SelectExpand` 或 `Data/SelectShrink`，原版默认 `ExpandMm=0.1`、`ExpandPx=1`；工具侧 `ShrinkType` 和 `ExpandOn` 另有合同。

设 `B` 为存储的载体局部边界，`P={-origin.x,-origin.y,page_width,page_height}` 为平移后的页面。Expand 按半径扩边 `B`；Shrink 始终扩边一个像素。扩边矩形与 `P` 有非空交集时，交集成为工作矩形 `U`；空交集则保留扩边矩形。因此有效载体可以支持完全位于页面外的工作区。

重建版要求 `U` 位于物理载体内，分配前检查有符号坐标运算。遮罩尺寸须能转换为原始坐标，存储大小须可表示。工作区超出安全物理范围时拒绝，不裁剪成近似结果。负半径、无效 mode 或 state、mask 尺寸不匹配及 Mask/VectorIndicated backing 缺失也会拒绝。lazy Rectangle 在载体内物化存储边界；已有 mask 始终是物理依据，包括 Rectangle 状态。

## 位与物理块

第一遍按列纵向扫描，第二遍按行横向扫描。Expand 对半径窗口求 OR；Shrink 求 AND。每个窗口仅包含 `U` 内的点，区外样本不作为零处理。因此 Rectangle 状态的实心整页即使收缩半径大于页面也会保留。

Expand 创建全零 scratch mask，将纵向结果写入 scratch，再将横向结果写入原物理 mask 的副本。Shrink 将原 mask 完整复制到 scratch，执行纵向运算，再将 scratch 完整复制到结果并执行横向运算。两种操作均保留 `U` 外的位。

除位规则外，物理块所有权还遵循原版写游标。对扫描线 `[L,R)`，每次 transition 比较当前源位和前态，前态初始化为第一个源位：

| 操作与 transition | 可写游标区间，包含最终游标 |
| --- | --- |
| Expand，已选保持已选 | `[i,i]` |
| Expand，已选变未选 | `[i,min(i+radius,R)]` |
| Expand，未选变已选 | `[max(i-radius,L),i+1]` |
| Shrink，已选变未选 | `[max(i-radius,L),i]` |
| Shrink，未选变已选 | `[i,min(i+radius,R)]` |

区间中位于载体内的每个点都会访问对应块。最终游标可在 `U` 后方分配空块；零半径也可在位不变时分配块。Grow 的 scratch 分配随 scratch 丢弃；Shrink 的 scratch 分配通过完整复制转入结果。两种操作都不优化块。

实现用线性前缀计数计算位，以物理 tile 区间记录游标访问。工作量按扫描像素和 tile 区间增长，不按半径乘 transition 数增长。候选和临时存储取决于补齐后的实际位图、块表和扫描线缓冲。

Expand 提交 Mask 和 `bounds=U`，包括全零结果。Shrink 使用完整结果载体的已选位 extent，包括 `U` 外的 stray bits。收缩结果为空时清除 state、bounds、origin、backing 和指示缓存，保留载体尺寸和矢量 flags。非空结果保留原点和载体尺寸；旧 VectorIndicated 状态清除缓存及其原点。

## 历史、取消与证据

`Document::morph_region_selection` 使用 `edit_region_selection`，将浮动结算和新选区作为一个历史项发布。Undo/Redo 遵循共享选区规范化规则。纯选区编辑保留普通画稿和 dirty 状态。独立命令发布和未配对的选区回放按[矢量指示合同](vector-indication-contract.zh.md)刷新原版矢量指示字段。无效输入、分配失败或观察到停止请求时不发布候选，保留已有 Redo。计算前、扫描线之间和返回候选前检查停止；取消以异常报告。

静态证据为 PaintMan 6.6.0：PaintMan Win32 的 `sub_677F00` 编排操作；第 `635489` 行的 `sub_584600` 和第 `636021` 行的 `sub_584B70` 实现两遍运算。毫米换算为第 `593727` 行的 `sub_56AA40`。rcwCmn Win32 提供空交集保留行为；该 DLL 导出第 `166543`、`149197`、`38413`、`38576` 行提供写锁和游标分配行为。

专项测试枚举全部 3 乘 3 mask，在半径 0、1、4 下与独立二维方形窗口 oracle 比较。字面量案例覆盖页边、页外工作区、stray bits、空扩张、指示缓存清理、物理游标分配、毫米换算、历史、浮动结算和发布失败。

```sh
cmake --build build/macos-arm64 --target paintman_selection_morphology_contracts paintman_selection_invert_contracts paintman_selection_contracts paintman_floating_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(selection_morphology|selection_invert|selection|floating)_contracts$'
```

接口提供 headless C++ 执行。距离对话框持久化和菜单接线是独立集成。验证使用本地核心测试和原版代码静态分析；原版运行比较、Windows、鼠标控制和真实数位笔检查属于独立范围。
