# Contrast 文档驱动合同

本文是[英文权威合同](../filter-contrast-document-contract.md)的阅读译本。

## 接口与所有权

```cpp
FilterDriverResult Document::apply_contrast_filter(const ContrastSettings&,
    std::stop_token = {}, const std::string& label = "Contrast");
FilterPreview Document::capture_filter_preview(FilterKind, std::stop_token = {}) const;
FilterDriverResult FilterPreview::run(const FilterSettings&, bool cached_preview = true,
    std::stop_token = {});
FilterDriverResult Document::commit_filter_preview(FilterPreview&,
    std::stop_token = {}, const std::string& label = "Filter");
```

普通 Contrast 使用[共享 Document driver 和受保护 preview 协议](../filter-gaussian-document-contract.md)。Raster 命令 query 接受五种 primary family；执行接受其中排除 `10000400` 的四种。该 family 上的 Apply/repeat 不执行 Contrast。Setup 打开 ownerless 纯参数对话框并保留接受的参数。Chart 和 Adjust 消费者使用独立路径。

Owner mark/visibility/operability、active mode4 和按存储顺序的 marked-visible 遍历遵循共享 driver。Common 宽高/深度必须匹配解码后的 canonical 存储；plane Common 与 raster DPI 可不同。Settings 在 capture 分配之前复制，两个整数字段均要求在-127..127内。低深度1/2/8/16返回正常 worker false；24/32/64执行。每个 preview 持有深复制 baseline，绑定到一个 Document，副本共享单次 token。调用方串行访问，join worker 后接受，并保持原 Document 存活。

## BYTE 表与物理存储

普通 Contrast wrapper 独立于 raster 深度构造新的256项 BYTE 表。Contrast 与 brightness 使用既有[BYTE 数值 builder](../adjust-render-contract.md#table-construction)组合。写入如下：

|目标|普通模式，包含mode5|Mode4|
|---|---|---|
|32|完整 alpha BYTE 非零时映射 B/G/R BYTE|映射 alpha BYTE|
|64|完整 alpha WORD 非零时用 B/G/R 高 BYTE 查表，写入 `mapped << 8`，清零各低 byte|用 alpha 高 BYTE 查表并写入 `mapped << 8`；保留 RGB|
|24|使用 stride3，以第四物理 byte 门控 B/G/R|用 red 表映射第四物理 byte|

64位 identity 参数也可量化 RGB：`{0x1234,0x5678,0x9abc,1}` 变为 `{0x1200,0x5600,0x9a00,1}`。Mode4 改为量化 alpha。Adjust 渲染也消费 BYTE 表，但将表值乘257扩展；其 writer 保持独立。Raster/DocumentData 滤镜 adapter 保留自己的完整 WORD 数学 profile。

原版入口写锁先物化 tile00，再检查 block existence。成功时保留该 tile，即使 identity、alpha0 或 mask 全零。缺失 RGB24 tile00 先变白，并作为 present 扫描：1×1目标、brightness-20得到不透明 RGB235。其他普通模式缺块保持缺失。Whole-surface mode4 仅在表将0映射为正值时填充其他缺块；RGB 为白色，alpha 为表值，RGB24 保留白色。带选区的 mode4 在逐像素选区检查之前物化每个逻辑 tile。已有 padding 保留，执行保留全部 backing。

RGB24 第四 byte 写入可改变当前所选样本之外的下一 B 样本或 padding。物理 tile 位置 `(255,255)` 会访问未拥有的第四 byte；实际准入该访问时拒绝完整现代候选。整幅 missing-block RectFill 路径避开该访问。`changed_pixels` 统计最终逻辑差异；padding-only 变化可对应零计数。Storage allocation 独立于正常 worker success 报告。

## 选区与 history

```text
delta = selection.origin - owner.origin
R = intersect(stored_bbox + delta, actual_target_page)
q(x,y) = trunc0_each((x,y) * owner.CommonDPI / child.CommonDPI)
```

State0/1 扫描实际页面并忽略 bbox、原点和 bitmap。State2–4 先构造未缩放 `R`；交集为空则返回正常 false。每个目标像素随后检查 `R.contains(q)`。State3/4 还采样实际 bitmap 的 `q-delta`；缺失或超出 carrier 的 bit 排除该像素。Carrier DPI 不增加比例。Raster DPI 不控制该谓词或 BYTE 表。Child Common 原点不增加平移。

Owner DPI100、child Common DPI200、bbox `{1,0,1,1}`、delta为零时，仅目标 x2/3通过。Bitmap bit `(1,0)` 在任何 carrier DPI 下都选中相同两点。Early clipping 在逆向映射前使用实际目标页，因此 raw bbox 完全位于该页之外时直接 false，即使另一种变换后的谓词可能选中像素。

Wrapper 备份完整 child，在正常 false 时通过 CopyAll 恢复，包括缺块、完整物理字节和 padding。实现通过丢弃该 child 的私有候选得到相同恢复结果。共享 prebinding dirty 和前序成功 child 写入保留。正常1/2不新增 history 并保留 Redo；1219即使 identity 或 item 为空也记录 typed bound ROI history。因此 state1 可在 binding 窗口为空时运行整页 worker。Cached preparation 不预绑定，接受时对任何 ready 正常结果记录1219，使用逐 child history 窗口。关闭预览保留普通公共窗口/状态策略。History 窗口与 worker 谓词保持独立；回放保留各 bound ROI 之外的存储。Save 清除 native raster dirty。

## 限制与证据

所有 child 在 capture、BYTE 表、整页扫描、COW、新 clear tile 和 typed history 之间共同核算存储和工作量。无效存储、坐标溢出、分配拒绝、过期 capture 或观察到 stop 时，完整 live 文档和 history 保持不变。这些现代拒绝与原版 normal-false child 恢复独立。

静态目标为 PaintMan6.6.0.0 x86 与 rcwCmn6.5.8.0。PaintMan 定义新的 BYTE 表 `65DE60 -> 614A20 -> 614AD0(1)`、worker `654220`、备份/恢复 `653F00/653F80`、逆向映射 `61F920` 和 marked driver `651960`。第988631–988688行的64位 BYTE leaf 清除低 byte。rcwCmn CopyAll 路径 第171231–171291行在恢复时保留完整物理块并删除原本缺失的块。

`tests/filter_contrast_document_contracts.cpp` 覆盖字面量 WORD 量化、物理 RGB24 写入、入口00及mode4存储、低深度正常失败、逆向DPI矩形/mask、遍历、typed普通/cached history、分配拒绝、参数重入、过期选区、取消及累计限额。MainWindow 将 direct/setup/repeat 路由到这些 Document API。采样视觉预览保留 Raster adapter。原版 runtime 像素、x87 一致性、视觉 parity、其他版本、Windows 和实体输入不在这些证据范围内。
