# 固定卷积 Document 驱动合同

本文是[英文权威合同](../filter-convolution-document-contract.md)的阅读译本。

## 接口与所有权

```cpp
FilterDriverResult Document::apply_fixed_convolution_filter(FilterKind,
    std::stop_token = {}, const std::string& label = "Fixed filter");
```

此方法接受 `SharpSoft`、`SharpHard`、`BlurSoft`、`BlurHard`，参数为 `std::monostate`。它使用[共享不可变捕获与 typed history 协议](../filter-gaussian-document-contract.md)。Preview 副本共用一个 token；调用方串行访问，在接受前等待计算完成，并保持原 Document 存活。每次 run 从冻结的 baseline 开始；成功接受消费全部别名。

Query 接受五种 A5 owner：`10000100/10000400/11000800/11001000/18004000`，要求 owner 可见、current child 有效，并存在可见、marked、operable child。允许 current mode4。实际 raster 执行仅接受除 `10000400` 外的四种 family；命令处理该剩余 family 时不执行固定滤镜，raster convenience API 则拒绝。Dust 的 secondary family，包括 Shape `14002000`，不满足此 query。

执行要求 owner marked、可见且 operable。Current mode4 仅执行可见 current child；其他模式按保存顺序访问可见 marked children，允许通过其他 child 准入后执行自身 busy 的 child。普通执行在这些门控前，选区为 cleared 时绑定每个 child 的整页；其他选区状态使用 child0 映射并裁剪公共窗口，结果非空才绑定全部 children，包括逐 child 裁剪后窗口为空的 child，结果为空则完全跳过绑定。Cached 计算不执行预绑定。Common/raster 的宽高与深度相符；owner Common、child Common、raster 和 carrier DPI 分别保持正且有限。

## 计算、copyback 与 backing

`6579F0` 创建实际深度、宽高和 raster DPI 相同的临时图，完整复制 source，包括物理 padding 与稀疏拓扑。它调用 `651C30(source,temp,preset,mode4)` 并保留该 worker 的 Boolean。计算成功后调用 `656980(plane,temp)`，忽略 copyback Boolean。

|源深度|计算|正常完成后的 source 拓扑|
|---|---|---|
|1/2/8/16|成功 identity 分支；copyback 在锁前拒绝|原 tile 和字节保持精确不变|
|24|成功 identity 分支；copyback 在选区前锁定 entry00|原 tile 加 `(0,0)`，新块初始化白色 BGR|
|32/64|先整页卷积，后判断选区|全部逻辑 tile，包括空选区矩形或零 mask|

RGBA 计算使用初始位置为 `(-1,-1)` 的可写锁。每次有效源读取前移动 source 游标，每次输出前移动 temp 游标，这些移动物化两张图的全部逻辑块。缺失 RGBA backing 的完整物理块为白色 RGB、零 alpha。已有 source padding 保持原值；计算与 copyback 仅写逻辑样本。Unlock 不执行 Optimize。

四种3×3 kernel 为：

|预设|按行排列的系数|除数|
|---|---|---|
|SharpSoft|`1,-12,1,-12,144,-12,1,-12,1`|100|
|SharpHard|`0,-1,0,-1,6,-1,0,-1,0`|2|
|BlurSoft|`0,1,0,1,4,1,0,1,0`|8|
|BlurHard|`1,2,1,2,4,2,1,2,1`|16|

源坐标分别钳位到页面边缘。各存储分量做有符号加权求和、向零除法，再钳位到255或65535。Mode4 只卷积 alpha，保留存储 RGB；其他模式卷积完整 RGBA，包括 alpha0 下的 RGB。Mode5 不增加白键。WORD getter 消费完整 WORD 通道。临时输出写入不改变后续源样本。

只有最终 copyback 消费选区。State0/1 复制实际整页。State2–4 先将存储 bbox 加 `delta=selection.origin-owner.origin` 后与原始 raster page 相交。空交集使 copyback 返回 false，但 wrapper 仍成功，并保留 source 读取物化。否则每个中心用 `q=trunc0(pixel*owner.CommonDPI/child.CommonDPI)` 测试该原始矩形。State3/4 另测原始 carrier 的实际 `q-delta` bit。Raster/carrier DPI 与 child origin 不增加映射，整页计算独立于这些门控。

RGB24 copyback 以步长3复制第四字节的 identity 值。重建直接保留已拥有的邻接字节与 padding。实际命中的最后物理样本若第四字节落到 tile 外，则现代策略原子拒绝整批候选；排除该样本可安全执行。未选中的缺失非00 RGB24 块保持缺失。

## 发布、历史与限制

每次正常完成的 canonical worker 均成功，包括低深度 identity、空最终矩形、零 mask 和完全相同的输出。成功记录 Applied typed history，并更新现有命令 repeat 后端。普通预绑定使用 child0 映射的公共窗口；cached 接受使用每个 child 自己的窗口并跳过空 binding。回放仅改变这些窗口。空窗口 history 在 Undo 后仍可能保留整页 source 物化。实际 binding 设置的 dirty latch 保留到 Save。

现代无效输入、不安全物理访问、分配失败、取消、stale 接受和资源耗尽保留全部 live 内容与 history，包括前序私有 child。捕获、source/temp backing 和 history 共同核算存储和工作量。RGBA整页计算每逻辑像素计64单位，另计物理分配/克隆与块访问。RGB24空 copyback 不执行未消费的样本扫描；低深度不执行像素卷积。Raster/DocumentData adapter 保留[独立低深度合同](../filter-convolution-low-contract.md)与现有高深度 region 策略。

## 证据与检查

静态目标为 PaintMan6.6.0.0 x86 与 rcwCmn6.5.8.0。PaintMan 在 `651B40` 定义系数；`651C30` 位于983919–985006，wrapper `6579F0` 位于994053–994401，copyback `656980` 位于992502–993308。Mode4 标量 setter 位于984258–984271与984729–984745。`61F920` 位于899206–899265，提供 inverse Common-DPI 点。rcwCmn 在166633–166643设置可写锁，149637–149650与149279–149338处理有效 MoveCursor 分配，144279–144345与144489–144565定义完整 typed clear；171231–171278的 CopyAll 保留物理字节。

`filter_convolution_document_contracts.cpp` 检查两种 RGBA 深度的四组独立 impulse kernel、alpha-only mode4、七深度、整页读取物化、空/零 mask 成功、padding、inverse-DPI mask、marked siblings、普通/cached history 窗口、分配拒绝、取消与累计限制。现有低深度测试覆盖独立 Raster adapter。原版执行、任意 x87 状态、runtime 像素 golden、其他版本、UI/UX、Windows 与实体输入不在本证据内。
