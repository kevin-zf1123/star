# 矢量 Airbrush Effect

`apply_vector_airbrush_effect` 在私有 Paint/Select owner 上执行 `EDIT_AIRBRUSH` 的矢量分支；`execute_vector_airbrush_effect` 经 Document 的局部 Paint 历史发布结果。现有 `airbrush-effect` 命令将符合条件的矢量目标分派到这个入口。它与点列 ABEF 工具及 Batch AirBrush 列分别建模。

```cpp
VectorAirbrushEffectResult apply_vector_airbrush_effect(
    DocumentData&, const VectorAirbrushEffectRequest&,
    const RegionSelection& selection = {}, std::stop_token = {});
VectorAirbrushEffectResult execute_vector_airbrush_effect(
    Document&, const VectorAirbrushEffectRequest&, std::stop_token = {});
```

请求携带独立毫米／像素设置，以及可选 application selection flags。未覆盖 flags 时，Document 入口优先使用 application 值，再回退到实际 selection 的 flags；纯数据入口直接使用 selection flags。像素半径为零仍执行材质操作。毫米转换使用 owner DPI 与原版整数舍入，半径限定为 0–4096。

## 目标与 Region 收集

原版 query 读取 owner 可见性、`runtime_operable` 和当前 child 可见性。Paint212 与 fresh Select208 均支持两个 Paint child 别名。busy、marked、opacity 和 density 不参与该菜单 query。CEL loader 使用原生 family 表，重开的 Select208 不可操作，因此菜单和 CLI 拒绝它；内部 fresh Select 可使用 producer 及其局部历史。

collector 按保存的 Border 顺序遍历 Region，跳过空 outer loop，寻找当前 child 的 Face，并遵循下表：

| Application bit0 | Selection／child scope | 接受的 Region |
|---|---|---|
| 0 | Child scope0 | 所有非空 outer |
| 0 | Child scope 非零 | 当前 Face 存在，同时含 flag1 与 `0x10000` |
| 1 | State0 | 所有非空 outer |
| 1 | State1 | Face 缺失，或 Face 含 flag1 |
| 1 | State2 | 同一 Face 门控，并且 ANY rectangle 命中 |
| 1 | State3/4 | 同一 Face 门控，并且 ANY 实际 bitmap 命中 |

collector 将不同的 unsigned Color64 升序排列。已有 Face 提供 live color 字段，包括 Gradation／Texture 下保留的颜色；缺 Face 提供透明白。不同分类不超过一个时返回 handled，不创建材质或历史。Region 无须共享边。

State2 使用 `(selection bounds + selection origin − owner XY) × 16`。State3/4 的 Scope 框和偏移使用 document DPI／实际 carrier DPI，Region stencil 几何使用 Border DPI／carrier DPI。State4 消费真实 bitmap backing。

## Scratch、窗口与均值

令 `Do` 为 owner DPI、`Dc` 为当前 child DPI、`B` 为接受 Region 的保存框并集。初始 Q 将 `trunc(B × Do/Dc)` 的四边各扩一像素，Q 本身不裁剪。Scratch 图像和 mask 使用 owner 尺寸、32/64 位深度及 owner DPI；两者只在 `Q ∩ page` 绘制，几何固定 raw16。图像以 normal1 overwrite 读取实际 solid、Gradation 或 Texture；缺 Face 时只画 mask。保存的 Region、Loop 和 Model gate 继续生效。

Application bit0 且 state2–4 时，原生选区清理访问 Q 请求内的物理 carrier。目标 DPI 低于源 DPI 时不改 scratch，否则使用整数倍率 `trunc(Do/Ds)`；未访问的 carrier 外 bit 保留。随后 Q 改为整个剩余 mask 的紧 extent，空 Q 不发布。

`W = inflate(Q, radius+1)`。2–250 类时，仅在与 page 有正面积交集时替换 W；交集失败保留 W。超过 250 类始终保留 W。均值从冻结源读取，只写 `W ∩ page` 内接受的 mask center：

- 2–250 路径将 typed surface color 匹配到排序后的分类。BYTE 碰撞选择第一个原 Color64，完整 WORD 参与均值；分类图仅存在于 W 内。
- >250 路径读取实际 source pixel，32 位 BYTE 乘 257 扩展。邻域按 page 裁剪，并受 mask 门控。

设接受样本数为 T、非零 alpha 样本数为 P，则算术均值为 `A=floor(sum(A)/T)`，RGB 各通道为 `floor(sum(channel)/P)`，P 为零时取 65535。RGB 不按 alpha 加权，32 位输出取 WORD 高 BYTE。此菜单的 alpha-only 与 white-key 预处理均关闭。

例如两个相邻、各宽两像素的红／蓝矩形，在半径1时得到 `红、(170,0,85)、(85,0,170)、蓝`。低 WORD alpha 非零的颜色可量化为 A0：250 类路径能保留原 profile RGB，251 类路径读取 A0 像素并得到白 RGB。嵌入纹理字节保留该差异。

## 膨胀与材质发布

两次冻结源膨胀按 tileY、tileX、localY、localX 扫描。非透明源依次写自身及透明的左、右、上、下邻居。Center 限于 W，邻居可跨 W 但仍在 page 内；后访问者覆盖先访问者。第二次目标是未清空的原图，因此全透明的潜在 RGB 能跨两次操作保留。

一个共享 Texture 覆盖最终 W，page 外像素为白 A0。Flags 为 `0x12`，scale 位模式为 Float32 16，rotation／shear 为零，metadata 为空。原点为 `trunc(W.left/top × Dc/Do)`。可移植 producer 物化稠密纹理 block；这是存储策略，不代表原版 cursor 分配的稀疏拓扑完全相同。

每个接受的现有 Face 脱离旧材料、采用共享 Texture，并保留潜在 Color64。缺 Face 时新建且 color 为零。Border 几何及 Region membership 保持不变，不做 Region cutting 或 materializer pass。

结果以 owner-local `dirty` 返回 Q，以 `texture_window` 返回 W，以 `history_window` 返回经 `Dc/Do` 映射的 W。Document 将这个 raw 窗口传给 Paint binder 一次，由 binder 自行扩大16单位。Paint212 和可操作 fresh Select208 都使用局部 typed history。首次发布保留选区，不额外执行全局 indication refresh；typed Undo/Redo 保持既有刷新行为，并保留捕获窗口外内容。

## 运行时 Face 颜色

`Layer::runtime_vector_face_colors` 是仅保存非 solid、非零颜色的不可变稀疏 map。解码内存 Layer 时恢复这些值，`store_vector_paint_archive` 和 `store_vector_shape_archive` 同时发布 bytes 与 map。材料切换保留 receiver color，包括零 alpha RGB；普通快照保留 map，currency 检查比较其内容。

Native typed Face copy、新 owner COPY／import、layer merge donor clone 和 typed history 将非 solid color 清零，同 owner 的幸存 Face 保留它。CEL 仅为 exact solid1 保存 Color64；Save 保留 live map，重开清零非 solid color。Map 不序列化，也不使 exact-raw saving 失效。Layer 布局及历史 API 改变要求 C++ 调用方重编，CEL/PFF 格式不变。

## 边界与证据

分配图结构和快照前检查分段长度、记录数、引用数、子平面数和尺寸。各阶段累计核算存储和工作量，覆盖源快照、mask副本、projection、实际材料sampler、完整物理tile、均值support halo、膨胀与嵌入压缩。Paint history另有typed graph限制。不支持的graph或资源超限原子拒绝，取消不发布材料或历史。

Document要求 artwork 已完成活动变换，并在发布前核验content、selection generation、mask mutation generation及application flags。私有候选发布替代原版可能部分写入的失败状态。UI路由、原版应用执行、Windows和设备验证不在本合同范围。

静态证据来自保存的 PaintMan 6.6.0 x86 ASM：`66D990` query；`670850→5E53B0`执行；`5E4FC0`收集；`5C77E0/5C76E0` Scope；`5E22D0/5E0340` scratch；`5E1720/5E8700`选区清理；`5E2DA0/5E26D0`分类／surface分支；`5851F0`膨胀；`5E4050/5E58B0/5AAF70` Texture；`450C30/44EBF0`局部历史。`598F70/598FD0`、`5990A0`、`598CC0`和`598A70`分别区分材料替换、overwrite、copy及load的颜色行为。聚焦的vector Airbrush、latent color、Paint history、Batch及实际producer CLI测试使用构造的静态oracle与本地无界面执行。
