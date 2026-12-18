# Gaussian 文档驱动合同

本文是[英文权威合同](../filter-gaussian-document-contract.md)的阅读译本。

## 接口与所有权

```cpp
bool can_apply_document_filter(const DocumentData&, FilterKind);
bool document_filter_executes_on_layer(FilterKind, std::uint32_t family);
FilterPreview Document::capture_filter_preview(FilterKind, std::stop_token = {}) const;
FilterDriverResult FilterPreview::run(const FilterSettings&, bool cached_preview = true,
    std::stop_token = {});
FilterDriverResult Document::commit_filter_preview(FilterPreview&,
    std::stop_token = {}, const std::string& label = "Filter");
FilterDriverResult Document::apply_gaussian_filter(const GaussianBlurSettings&,
    std::stop_token = {}, const std::string& label = "Gaussian blur");
```

共享 Document 协议接受全部13个后端kind：Dust、GaussianBlur、[Contrast](../filter-contrast-document-contract.md)、[Level](../filter-level-document-contract.md)、[ToneCurve](../filter-tone-curve-document-contract.md)、[AutoContrast](../filter-auto-contrast-document-contract.md)、[HSV、ColorBalance、Unsharp](../filter-color-document-contract.md)及[四种固定卷积](../filter-convolution-document-contract.md)。`FilterDriverResult`、`FilterDriverStatus` 是既有 Dust 结果和状态类型的别名。Preview 持有深复制 baseline 及绑定到原 Document 的不可变选区见证。副本共享一个 token；调用方串行访问，join worker 后再读取 ready 或接受，并保持 Document 存活。每次 run 都从 baseline 开始并使旧输出失效。同线程重入被拒绝；成功接受消费全部别名。

Gaussian 命令准入要求 owner 可见，family 为 `10000100`、`10000400`、`11000800`、`11001000` 或 `18004000`，current child 有效，且至少一个 child marked、可见、可操作。执行阶段检查 owner mark/operability；child busy 标志不参与 query 或 execution 门控。Raster 执行接受其中排除 `10000400` 的四种 family。该 family 的交互命令打开纯参数对话框；repeat 不执行 Gaussian 操作。结算既有 floating selection 仍属于独立命令前序。

Owner 仅在 marked、可见且可操作时执行。Active mode4 child 可见时单独执行，不受自己的 mark 或 operability 限制。其他模式按存储顺序处理所有 marked visible child，通过 query 后包含 busy 或不可操作 child。支持 canonical1/2/8/16/24/32/64 位。Common 宽高和深度必须匹配 raster；Gaussian 接受各自正且有限的 plane Common 与 raster DPI。

## Worker 几何与采样

令 `A` 为实际 selection carrier plane0 矩形，`O` 为 primary owner 原点，`C` 为 selection 原点，`B` 为 stored bbox，`dp` 为 child Common DPI，`do` 为 owner DPI。Child Common 原点不增加偏移。

```text
pageLimit = trunc0_edges((A - O) * dp / do)
state0: work = pageLimit
state1..4: work = intersect(B + C - O, pageLimit)
PX radius = size_px
MM radius = (raster_dpi * size_mm) * 0x1.42850a142850ap-5
```

页面各边向零截断。选区 bbox 保持原比例。State0 忽略保留的 selection 原点；state1/2 使用矩形而不消费 mask 位。State3/4 按 carrier 样本 `(x - (C.x-O.x), y - (C.y-O.y))` 门控最终 RGBA 写入。Carrier DPI 不增加重采样。卷积仍读取未选邻域。Mode4 保留中心 RGB 并模糊 alpha；既有 host BYTE/WORD kernel 提供两遍处理和 capped support。

`A=[0,0,100,80)`、`O=(10,20)`、`dp/do=600/300` 时，state0 work 为 `[-20,-40,180,120)`。`C=(30,40)`、`B=[5,6,25,26)` 时，选区 work 为 `[25,26,45,46)`；任何 carrier DPI 下，目标 `(25,26)` 都采样 carrier `(5,6)`。Child DPI150/300/600 下，像素半径7仍为7；MM1.27 在 raster DPI150/300/600 下得到7.5/15/30。

非零选区与 page 的交集为空时返回正常 worker false。State0 即使 work 收缩为空也继续。正常外层 worker 在 lower operation 后返回 true，与像素或 backing 是否变化独立。无效输入、取消和资源失败使用重建的原子拒绝策略。

## Copyback、history 与发布

最终范围在裁到目标之前由原始 work 矩形构造：

```text
T = work edges rounded outward to multiples of256
D = [T.left-256, T.top-256, T.right, T.bottom] intersect target page
```

[低位深 copyback](../filter-gaussian-low-contract.md) 保留已有字节，并按各深度的规则物化。RGBA32/64 保留已有 raw padding，并确保与 `D` 相交的每个 tile 有 backing，包括选中像素之外的透明白块。执行阶段不做 Optimize。32 位下，页面右边缘的部分宽度片段在 `D.right==W` 且 `D.bottom<H` 时还访问 tile `(W/256,D.bottom/256)`；64 位最终 Copy 没有该尾块。新增 clear word 为 `0x00ffffff` 和 `0x0000ffffffffffff`。

全缺失769×769目标、零 mask、work `{768,300,1,1}` 时，32位 keys 为 `{(2,0),(3,0),(2,1),(3,1),(3,2)}`；64位少 `(3,2)`。两者均为零 changed pixels 及 changed storage。完全处于512×512目标之外的 work `{512,512,1,1}` 仍复制相交的 margin tile `(1,1)`。收缩为点 `(256,256)` 的 state0 work 复制 margin tile `(0,0)`。

普通执行预先绑定全部 child。Cleared selection 绑定各 child 全页；带选区时按 child0 Common DPI 映射 stored 矩形，裁到 child0，再对每个 child 使用该公共窗口。Child0 窗口为空时跳过全部绑定，worker 仍执行。绑定独立于 worker 变化设置 native raster dirty。首个 worker false 阻止后续执行。正常状态1/2发布已完成写入和 binding dirty，保留 Redo，不新增 item；1219 即使 item 为空也记录一条 typed ROI item 并清除 Redo。Undo/Redo 只回放绑定范围并保留 native dirty；Save 清除这些 dirty。绑定 history ROI 外的 copyback 不属于该 item 的回放范围。

Cached preparation 不预绑定。接受时使用每个 raster child 自己的 Common-DPI 选区窗口，跳过空绑定；任何 ready 的正常结果均记录1219，包括 driver1/2。关闭预览则保留普通公共窗口和状态策略。取消、拒绝、过期 capture 或分配失败保持 live 文档和 history 不变。接受失败后，ready token 仍可重试。MainWindow 将交互接受和 repeat 路由到这些 Document API；纯参数准入保持独立。采样视觉预览使用自己的 Raster adapter。

## 限制与证据

两个尺寸字段均被验证：有限 MM0..1000 和 PX0..20000。有效半径要求有限且最多 `INT_MAX/2-1`；support 上限127。几何要求适合 signed32，消费的 raster tile 要求 canonical 字节数和范围内 key。Capture、兄弟目标和 history 准备共同核算存储和工作量。RGBA 在分配前计入稠密 temporary/output tile 容量与卷积 tap 访问；最终 clear tile 每个增加完整 backing 和65,536工作单位。这些限制及异常失败原子性属于现代策略。

静态目标为 PaintMan6.6.0.0 x86 与 rcwCmn6.5.8.0。PaintMan 定义 query `6552E0`、marked driver `651960`、transaction `6540D0`、worker `65C0A0`、初始化 `658650`、两遍 `65A590`/`659120` 和最终 Copy `6583B0`。横向处理持有 final scratch 写锁，在 mask gate 前移动游标；baseline Copy 和透明白样本共同保证完整 `D` backing。rcwCmn 的 Copy32 第219249–219267行定义末尾 `NextCursorY`；Copy64 第197787–197805行在 source present 时抑制最后列前进。

`tests/filter_gaussian_document_contracts.cpp` 覆盖原版准入/遍历、字面量几何/mask/复制范围、独立 DPI 通道、正常失败发布、缓存接受、typed replay、过期 capture、参数重入、分配拒绝和累计限额。原版 runtime 像素、x87 一致性、采样/live视觉 parity、其他版本、Windows 执行与实体输入不在这些证据范围内。
