# Score 时间轴 SWF 导出合同

`export_score_swf` 经关联 CutFolder 导出已接受 Score bank 的全部列，矢量几何与材质共用[单文档 SWF 合同](../swf-export-contract.md)中的序列化器。本路线依据 PaintMan 6.6.0.0 x86 静态汇编恢复；[英文合同](../score-swf-export-contract.md)为权威，本文是阅读镜像。

## API 与所有权

```cpp
std::vector<ScoreSwfColumnResult> export_score_swf(
    const ScoreDocument&, const CutFolderRoot&,
    const std::filesystem::path& output_root, ScoreSwfOptions,
    BatchImageCodecs = default_batch_image_codecs(), std::stop_token = {});
```

调用者提供已展开的 CutFolder，并保持两个 owner 稳定直至返回。导出器在调用 decoder 前快照列 marker/label、组索引与源路径，读取素材并发布输出，保留 Score/history 和当前 root/CF06 内存索引；不展开或关闭传入 root。codec adapter 解码已准入内存并负责自身分配限制，decoder 异常向外传播。

`ScoreSwfOptions` 包含已接受的 `key`、`inbetween` 开关。kind1 先按存储顺序处理启用的 Primary 全列，再处理启用的 Derived 全列；kind2 强制只处理 Derived。每列结果包含 bank、零起算列号、路径、字节数及 `generated`。禁用列（`field == 0`）或无匹配组时路径为空，不写文件。

## 素材与输出命名

kind1 先搜索 BG/common，再搜索所选 Key 或 Inbetween 集合，不搜索 Layout。kind2 仅搜索一次 Inbetween 集合，包括名为 `-BG` 或 `-LO` 的 child。组 basename 按 ASCII 不区分大小写，首个匹配组胜出；名字附加 flags 不改变其集合。

组的 `flags & 8` 决定数字匹配；其他组按 first-NUL 完整 label 与已存 CF06 `number` 区分大小写比较。数字匹配查最右侧连续十进制串，将正值 clamp 到6000，ASCII 大写化后保留紧接的最多两个 suffix 槽（`A..Z`、`0..9`、`+`、`-`）；无效槽终止 suffix，无数字或零则无匹配。不把 label 的点号当扩展名删除：`1.2` 匹配2。保持索引顺序，首个匹配的已存编号提供已存 filename；不使用 `position` 或从 filename 重算编号。

```text
Primary: OUT/<Cut basename>/-Key/<Group basename>/<Group basename>.swf
Derived: OUT/<Cut basename>/<Group basename>/<Group basename>.swf
```

两列映射到同组时按列顺序发布同一路径，与原版遍历一致。没有初始化电影的列保留先前输出。

## 帧状态与几何

仅 exact marker1 选择 CEL，exact marker8 清空 placement；其余值包括9均保持现有 placement。每行恰好一个 ShowFrame，缺失和清空行也计入。marker1 缓存使用八字节 label 的原始 first-NUL 内容，区分大小写；因此 `1a`、`1A`、`0001` 即使数字查找落到同一源，也可分别定义图形。

首次缺失 entry/file 或载入后没有合格矢量根时，清空旧 placement 并缓存 `{first ID=0, depth count=0}`。合格根的空几何会初始化空电影并缓存 `{0,1}`。命中缓存先清空，再恢复缓存 depth count，然后在 depths1..<count 放置 `first ID + depth - 1`；缺失缓存命中后 live depth 保持0，直到下次 clear。保留原版连续 ID 回放：有正框但无边的 child 会消耗 ID，若它位于两个已输出图形之间，回放可能引用未定义的 ID。这是 raw 序列化一致性，不保证播放器渲染结果。

首个合格根按其文档 Frame 框固定舞台。令 `px` 为 BaseInfo DPI 下的原生 Length 换算，`W=px(4)`、`H=px(5)`、`L=px(2)-trunc(W/2)`、`T=px(3)-trunc(H/2)`；其后以这些 L/T/W/H 代入单文档变换公式。后续新载入有效 CEL 各自提供 origin、owner DPI/scale；后续 Frame 尺寸不替换或重新校验舞台。全部合格 child 共用序列化器。FPS 来自 Score，头部帧数包含全部行。始终没有初始化根则不生成文件。

## 发布与现代安全域

完整生成一列后才创建其目录并原子替换文件，保留已有目录和无关内容。这有意替代原版目录重置与直接截断写入。失败保留该列先前输出，已完成的前列继续保留；不提供整目录事务或回滚。

路径采用有界原生 ASCII 域、直接 component 和祖先 symlink 拒绝，只允许既有 macOS 系统别名 `/tmp`、`/var`。发布首列前收集完整源身份：SXF 绑定、root metadata/management、model 绑定、所有已展开 child 的 CF06 和索引源路径。输出别名（包括后列源的 hardlink）在首个文件发布前拒绝；原子替换前复查祖先、文件类型、源等价身份和取消。并发文件系统修改不在所有权保证内。

Score 尺寸保留 codec 现有上限。现代准入要求 FPS1..255、首舞台正 fixed16、有界数字换算与 ASCII 编号，替代原版未检查的截断/溢出。所有列共同累计源元数据、读取、解码文档、遍历、序列化和输出。每个 SWF 的长度必须能写入 32 位字段。每个 CEL 仍受单文档 wire/record/reference/位宽限制。普通图像解码后可以没有合格矢量根，本路线不将 raster 渲染为 SWF。

## CLI 与证据边界

```sh
build/macos-arm64/paintman_process CUT/CUT.sxf OUT score-export-swf \
  --swf-key 1 --swf-inbetween 1
```

两个 bank 开关均须显式提供0/1，不杜撰原版 dialog 默认值。输出是目录，`-` 与其他 operation 的参数拒绝；现有 Score workflow 关联选项仍可用。JSON 返回 `operation` 和 `columns`，每项含 `bank`（1/2）、`column`、`path`、`generated`、`bytes`。workflow Open/Close 可创建缺失 CF06、发布 pending 索引或生成 model 缩略图，遵循[Score 工作流合同](../score-workflow-contract.md)，这些关联写入与 const 导出 API 分属不同阶段。

PaintMan Win32 静态锚点：独立分派 `524B50` case0x12；outer `689C70`1076298–1076526；column `689370`1075343–1076087；clear `6870B0`1071958–1072024；RemoveObject2 serializer1340136–1340193；Frame `4FCCD0`411799–411904；group `4F76A0`402024–402223；entry `4F78A0`402231–402413；label parser `4C5910`320237–320547。serializer 后端简写伪代码服从这些指令，尤其初始化根门和原始 cache key。

focused 验证比较独立组合的完整时间轴字节，覆盖原版 ID 空洞回放、exact marker、首舞台/后续变换、missing/blank、CF06匹配、kind2、源保留、symlink/hardlink拒绝、取消、部分失败和真实 CLI。仅运行重建 macOS CPU core/CLI；不运行原版、SWF 播放器、UI/UX、Windows、数位笔、鼠标控制或设备。[CutFolder直接通道导出器](../cut-folder-swf-export-contract.md)提供独立的无cache CF06路线。fresh package已接metadata/model binding clone、原始SXF与CoreRETASScore sidecar；Score过滤已接package；普通栅格ScoreImage使用独立的[页导出API/CLI](../score-page-export-contract.md)；QAction/dialog接入仍不属于这些headless路线。
