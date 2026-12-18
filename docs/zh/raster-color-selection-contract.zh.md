# 光栅颜色选区

```cpp
enum class SelectionColorCommand { Color, NotColor, ColorAdd, ColorSpace };
bool can_select_raster_color(const DocumentData&, SelectionColorCommand) noexcept;
RegionSelection select_raster_color(const DocumentData&, const RegionSelection&,
    SelectionColorCommand, Pixel reference, bool additive_space = false,
    std::stop_token stop = {});
bool Document::select_raster_color(SelectionColorCommand, Pixel reference,
    const std::string& label, bool additive_space = false,
    std::stop_token stop = {});
```

这些 headless 接口实现 `SELECT_COLOR`、`SELECT_NOTCOLOR`、`SELECT_COLORADD` 和 `SELECT_COLORSPACE` 的光栅分支。Color 和 NotColor 替换选区，ColorAdd 添加选区，ColorSpace 使用显式 additive 修饰。`Pixel` 提供逻辑 WORD RGBA 通道；byte 比较读取各通道高字节。

## 准入和坐标

query 要求当前 owner 与 plane 可见、plane 属于光栅族，且 owner 没有辅助 `0x40000000` 位。ColorSpace 还要求 plane mode 不为 4。busy、selected flags 和 Wand 的特殊 plane-family 门控不参与此 query。query 只判断命令门控；执行阶段另行校验 canonical decoded 存储和分辨率元数据。

worker 将页面按负 owner 原点平移，与来源 offscreen 相交后扫描。每个来源像素按 `owner.origin - selection.origin` 平移到现有选区载体。child 位置及来源与 owner 的 DPI 比例不对坐标进行重采样。既有选区覆盖、seed、连通性、CloseGap 和 ColorMargin 不限制扫描。

结果保留载体尺寸和 vector flags。非空结果通过 control 0 的 direct-mask 路径组合 tight incoming extent，不运行 ShrinkType validator。空 Replace 清空 state、bounds、origin 和 backing，保留载体尺寸；空 Add 保留旧选区。低于 32 位的 ColorSpace 返回旧选区，但 Document 命令仍记录已准入的历史项。

## 相等与缺失存储

| 存在来源块的位深 | Color 相等条件 |
| --- | --- |
| 1 | 存储 bit 等于参考 WORD alpha 是否非零 |
| 8 | 存储 byte 等于 `255 - (reference.r >> 8)` |
| 2、16、24 | false |
| 32，普通 mode | 精确 packed byte RGBA，包括透明 RGB |
| 64，普通 mode | 精确 WORD RGBA，包括透明 RGB |
| 32 或 64，mode 4 | 存储 alpha 等于该位深的参考 RGB 灰度 |

灰度为 `(4897*R + 9611*G + 1876*B) >> 14`，32 位使用通道高字节，64 位使用完整 WORD。参考 WORD RGB 为 `1234/3456/5678` 时，灰度分别为 byte 45、WORD 11786。

32 位 mode 5 先接受精确相等。若参考 WORD alpha 为零，或转换后的 byte RGB 为白色，还接受所有 byte RGB 为白色的 present 像素。64 位 mode 5 保留精确相等。

来源缺块走独立分支：所有位深均匹配 WORD alpha 为零的参考色；32 位 mode 5 还匹配 byte RGB 为白色的参考色。此分支独立于 absent raster getter 的默认 RGB。NotColor 对相等结果取反。例如参考色为透明黑时，present 透明白不满足普通 32/64 位相等，missing 像素满足，present 透明黑也满足。

## ColorSpace

ColorSpace 选择非零 alpha 且超出已恢复 YIQ 阈值的像素。缺块不贡献像素。设归一化通道为 `r`、`g`、`b`：

```text
Y = .299*r + .587*g + .114*b
I = .596*r - .275*g - .321*b
Q = .212*r - .523*g + .311*b
C = sqrt(I*I + Q*Q)
select = (Y + C > 1.05) || (Y - C < -.2)
```

归一化使用原 Float32 常量：byte 为 bits `3b808081`，WORD 为 `37800080`，随后按原版执行 Float32 spill。系数为 Float32 值。算术按程序默认的 53 位 x87 精度执行，显式保留 binary64 运算次序和严格的 binary64 阈值。实现通过共享 numeric adapter 阻止融合乘加收缩。

不透明黑、白、红、绿、蓝、黄、品红、青的 literal 结果依次为 `0,0,1,1,1,1,0,1`；透明红的结果为零。

## 物理块和历史

来源块存在时，先以写锁访问映射的 scratch piece，再判断像素。worker 保持该写锁扫描 extent 时，会物化整个 scratch 载体。非空 extent 将此 scratch 交给选区组合；默认发布的是 tight Copy/OR 结果，而非整张 scratch。

同坐标一位 Copy 保留游标拓扑。整表面 CopyAll 保留全部来源块。256 像素宽 piece 使用 raw copy/clear，不执行末尾游标推进；更窄的 piece 在最后一行后仍执行 NextY，present 和 missing 来源均如此，因此载体内下一 tile 行可能保留零块。Copy 不执行 Optimize。512×512 载体仅在 `(1,255)` 有选中位时，Replace 保留 `(0,0)` 和 `(0,1)` 两块；同一行上的完整 256 像素宽 piece 只保留 `(0,0)`。

Document adapter 先结算既有浮动内容，再扫描，并将结算与选区历史组成一步。每次准入均记录选区项，包括无命中或低于 32 位的 ColorSpace no-op。纯选区工作保留普通画稿和 dirty 状态。独立发布和未配对的选区回放可按[矢量指示合同](vector-indication-contract.zh.md)，根据结果位图和当前偏好更新其他已准入矢量 owner 的指示字段。原生选区重放可能解析未指定的载体尺寸；既有图层增删历史维护自己的 active-owner markers。

adapter 在私有 Document 中完成操作及全部历史分配，准备完成后检查当前 generation、选区、浮动身份和准入，再通过不会抛异常的 swap 发布。分配失败、已观察到的停止或重入导致旧选区失效时，不发布候选，保留较新状态和既有 Redo。此原子发布策略属于重建版。

## 限制、证据和验证

遮罩尺寸和存储大小必须可表示。工作计数包括来源扫描矩形、完整载体 extent 和非空 incoming extent。无效 tile、不支持的 color order，以及不一致的 decoded 位深/分辨率在像素访问前拒绝。调用者需串行化所借来源数据的修改。

矢量分支使用当前 plane 的对象材质、独立一位 renderer 或 primitive marks，以及对应重放语义，不属于这些光栅入口。菜单和应用偏好属于独立集成。CEL/DGA/PFF 持久布局保持格式；新增 C++ API 的使用方需重新构建。

静态依据为 PaintMan 6.6.0：`sub_674D60` 是 query（PaintMan Win32）；`sub_675F70` 扫描相等（第 `1044903` 行）；`sub_676760` 扫描 ColorSpace（第 `1045785` 行）；`sub_674DC0` 及 byte/WORD adapter 实现数值判定（第 `1043143` 行）。灰度 helper 为 `sub_425E10`、`sub_425E40`。保持写锁的 extent 扫描依据 rcwCmn Win32 和地址 `10553680` 的 `GetExtentRect`；一位 Copy 从第 `215671` 行开始。

测试使用七位深 literal 像素、missing/present-zero 区别、alpha/white-key 与灰度样本、YIQ 调色板结果、载体平移、无重采样的 mixed DPI、空/Add 结果、仅游标分配的块、历史、既有浮动结算、分配失败、取消及分配触发的选区重入。

```sh
cmake --build build/macos-arm64 --target PaintMan paintman_selection_color_contracts paintman_selection_contracts paintman_selection_tools_contracts paintman_selection_invert_contracts paintman_selection_morphology_contracts paintman_floating_contracts paintman_document_history_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(selection_color|selection|selection_tools|selection_invert|selection_morphology|floating|document_history)_contracts$'
```

验证使用原版静态分析和本地核心执行。未执行原版 runtime 对照、Windows、鼠标控制和真实数位笔验证。

统一[Document颜色命令](selection-color-command-contract.zh.md)已为其认证profile接通native query/branch分派、私有发布及unpaired selection/floating历史。此显式producer仍沿既有准入和资源边界；local vector-owned结算及tool-command捕获仍独立。
