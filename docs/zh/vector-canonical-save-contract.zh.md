# 矢量 canonical 加载与保存

CEL/DGA 文档加载一次性重建原生运行时值。Canonical 保存通过原生字段 mask 与池遍历顺序写出这些 live 值。独立 typed archive codec 仍是无损运输接口；对独立提供的 `Layer` 调用时保留 raw 值。

```cpp
DocumentData decode_cel(std::span<const std::uint8_t> bytes);
Bytes encode_cel(const DocumentData&, SavePolicy = SavePolicy::LegacyCanonical,
                 bool unchanged = false);
void Document::save(const std::filesystem::path&,
                    SavePolicy = SavePolicy::LegacyCanonical);
```

支持的 typed owner envelope 为 Line221、Vert-Line244、Temp20000200、Paint212、Select208、Ruler40004000、Shape40002000。渲染与编辑各有准入范围。渲染证书之外的有效 archive 仍可规范化已知字段，并保留旧 preview。

## 文档加载

`decode_cel` 将完整输入保存在 `DocumentData::original`。建立 `original_content` 之前，对每个有效 typed vector owner 执行下列仅属于加载阶段的规则：

| 运行时字段 | 加载结果 |
|---|---|
| 各池高水位 H | 最大 active packed ID；空池为 -1 |
| 每个 SC 的首个 width node | parameter bits 为 `0x00000000` |
| 每个 SC 的最后 width node | parameter bits 为 `0x3f800000` |
| Common.position unit 为 -2 | 构造默认值 -1 |
| Common.position reference 非严格正值（含 NaN） | 构造默认值 +0 |

H 重建覆盖六个基础池、六个 Paint 池及 Ruler／Shape 扩展池，枚举所有 active record，包括未归属记录。存储 header 用于预留原生页，不是加载后 allocator 的 H。

width 写入按“首节点、末节点”执行，因此单节点链最终参数为 1。内部及未归属 width node 保留位模式，scale 值和其他浮点字段不变。Common.position 使用原生 Length setter：保留 value 位模式，正无穷 reference 有效，不重算 cached x/y。该规则适用于 owner、普通 child 及独立 Border Common，不应用于 BaseInfo Length。

Stylos 的普通作画层和修正层先加载模型曲线，再加载线。文件中的 MC 父线编号须为负数或指向现存的 LC。若恰好有一条 LC 将该模型列为成员，载入它的成员表时会将它设为运行时父线，即使先前的字段指向另一条现存的线。正常保存写入该编号，未编辑文档以 `ExactRaw` 保存时则保留输入的四个字节。多个 LC 认领同一模型或 SC 父级不一致，仍会触发类型化归属检查。Win32 在 `595500` 执行回填，Mac i386 在 `11A570` 执行。[归档测试](../../tests/vector_geometry_contracts.cpp)

完整 owner 转换成功后才替换其运行时 `specific`。本阶段保留 high flags、未被成员表认领的负指针 sentinel、record 顺序和 suffix。不支持的 typed envelope 保留原 payload。`original_content` 因而描述加载后的运行时状态，而 `original` 仍保存完全一致的输入字节。

## Canonical 序列化

writer 解码并规范化私有 archive，不把仅属于写出阶段的变化安装到 live 文档。

| 字段 | 写出值 |
|---|---|
| MC、Face、Gradation、Texture、Shape flags | `flags & 0x0000ffff` |
| Ruler flags | `flags & 0x00f0ffff` |
| 负 nullable pointer index | -1 |
| 空 tagged MC target | kind 0、index -1 |
| 非空 embedded-Region target | kind 1，index 不变 |
| pool record | packed ID 升序 |

nullable 规范化覆盖 Vertex 邻接、SC 端点／parent、MC Line／target／CrossPoint、Loop Region、Region Face nodes、Face Region／material、material Face nodes 及 extension Line／Region pointer。intrusive member 顺序、重复 nullable node、LC selector 和非指针标量保留原含义与顺序。排序时 record suffix 跟随其 ID。Border 独立于普通 child 的 one-based ordinal 序列写出。

writer 使用当前 H；显式 `runtime_vector_high_water` lane 覆盖对应 archive 值。Ruler 使用基础 lane 0–5 与 extension lane 6，Paint／Select／Shape 使用十二个基础／Face lane。Shape extension H 保存在其有效 archive 中。释放遵循原生 cursor 规则：仅在 cursor 降低的分支中，释放 H 才降低 H。保存不压缩稀疏 live allocator，也不重复加载阶段的 width／Length 修正。

例如 active ID 只有 `{0}`，释放 slot 64 时仍存在低位空洞，则 live H 可保持 64。Save 写 64；重开重建 H=0，下一次保存写 0。字节稳定性应在重开后的状态再次 canonical 化后判断，不能要求任意 live allocator 与首次重开完全一致。

例如 Shape 初始含一个 solid Face、ID 0 的未归属 GradNode（H=0），且没有 Gradation；对该 Face 连续赋值三次双节点 GRAD 后，GradNode 池保留 ID `{0,1,2}`，live H=4。Canonical Save 写出 H=4；重开后重建 H=2，渐变记录和渲染像素保持一致。对重开的文档使用 ExactRaw，仍保留原来 H=4 的文件。

Texture image framing、压缩、tile presence、物理 padding 和 raw RCString 字节不变。Host raster Optimize 不作用于嵌入 Texture image。NaN payload、signed zero、缓存框、CrossPoint words、Color64、angle bits 均保留，例外为上述加载阶段的 width 和 Length 字段。writer 不重算几何。

## Save 发布与 ExactRaw

`encode_cel` 保持输入不变。`Document::save` 继续在文件替换成功后安装私有 normal-raster Optimize 结果，见[原生存储合同](../native-storage-contract.md)。live vector high flags 和非 solid Face 潜在颜色在 Save 后保留。saved baseline 保存 live 字段，并让 `original` 指向新序列化文件。

`ExactRaw` 直接返回保留字节，绕过 typed 规范化和 preview 生成。资格检查比较实际写出的 H：添加与当前 header 相同的 hint 不改变内容，改变被消费的 H 值则改变内容；owner writer 不消费的 H lane 被忽略。因此 canonical Save 后的 ExactRaw 会复现已保存文件，即使文件中的矢量 flags 与仍在 live 状态中的 flags 不同。

## 不支持的 payload 与资源

类型化规范处理检查分段字段宽度、有符号的记录池计数、引用和记录结构。不支持或结构损坏的图层保留原始数据。未启用的材质叶节点无效时保留原字节，周围的有效字段仍可规范写出。内存分配或转换失败时传播错误，不发布部分规范化结果。参见[资源计量](resource-accounting-contract.zh.md)。

payload 可以运输，不代表整篇 canonical preview 一定通过准入；原有渲染与资源检查仍独立。ExactRaw 不需要这些检查。`Document::save` 期间 source 改变或文件系统失败，继续遵循原有 guarded publication。

Opaque suffix 保留、不可变 raw 文件保留，以及 [Paint history](vector-paint-history-contract.zh.md) 的完整 child 安全修正属于重建策略，不代表原生 Save 保留所有输入字节。

## 静态证据与检查

已恢复的 writer 锚点为 MC `59FF00`、Face `598A70`、Gradation `59AE20`、Texture `5AB120`、Ruler `5A3930`、Shape `5A8950`、nullable pointer writer `5A13C0`／`5992D0`，以及 pool 枚举 `632B00`／`633830`。pool 加载使用 header 预留 `632440` 与 record 激活 `5A8490`；SC 加载规范化位于 `5A6C70`。rcwCmn Length 构造、read／set 与 raw write 是不同过程。

`vector_canonical_save_contracts` 检查独立 framing 文件、七个 owner family、flags mask、稀疏池顺序、pointer occurrences、load／live 分离、singleton width、extension 释放、raw Texture bytes、不支持载荷运输、Save 不变性与 ExactRaw。Codec、storage、history、floating capture 和 CLI 测试覆盖受影响 consumer。证据为静态逆向与本地 headless 执行，不代表原版 Windows 进程、真实数位笔、鼠标控制或 UI 验证。
