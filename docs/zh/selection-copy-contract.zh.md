# 选区 COPY 合同

```cpp
bool Document::can_copy_selection() const noexcept;
std::shared_ptr<const SelectionCopyPacket>
    Document::copy_selection(std::stop_token stop = {});
PlainPasteImport prepare_plain_paste(const DocumentData&,
    const SelectionCopyPacket&, bool shrink_selection = false);
```

headless COPY 导出独立持有的载体，不切走画稿、不结算浮动选区、不追加历史、不改变内容 dirty。当前实现原版默认 `LAYP+1DC=0` 的 selected-layer 配置。返回 null 表示 query 拒绝；非 null packet 且 `layers` 为 null 表示 query 已准入、worker 没有输出，不是全白图像。

execute 证书覆盖 canonical General `10000100`、Select `10008000`、RasterIndicator `18004000` owner 及普通 `10000001` raster child，另包含 PaintMono `11000800` 和 Gray `11001000` 及[Paint COPY 合同](selection-copy-paint-contract.zh.md)列出的 child，七种深度1/2/8/16/24/32/64沿既有 raw payload 内核。no-live owner DPI 必须等于 document，child 可为不同的有限正 DPI。child Common/offscreen 的 WH/depth/DPI 必须一致，child WH 还须等于 owner WH，因为原版 factory 按新 owner 尺寸创建 child；live full clone 则使用实际 child WH。物理图块、color order 及既有 raster 资源限制仍须准入。

owner/child opaque record、Common/collection/family suffix 及 owner private section 拒绝。child 普通 archived offscreen section 可以存在，也允许修改前的旧 archive；其后额外 private record 拒绝。这些原始字节不复制到新载体。已准入的 PaintMono color/main-line 合成及显式 CopyPaintAndLine 参数见[Paint COPY 合同](selection-copy-paint-contract.zh.md)；低深合成、非等 DPI、负 raw 请求、typed vector/Text、LAYP context、CUT 与常驻本地/外来写回见[工作流合同](selection-clipboard-workflow-contract.zh.md)；非法 selected participant 仍使整项准备原子拒绝。

## 查询与 selected-layer 执行

query 沿 `66E480(window,1,0)`，live floating 立即准入。否则检查 visible、selected owner 和原版表中的有效非零 family，排除 Frame/Adjust。普通启用族为 `11000800`、`11001000`、`21200000`、`18004000`、`40020000`、`10008000`、`10000100`；Text `40000800/48040800` 另有 child0 visible shortcut，其 execute 不在本轮证书内。

普通 visible child 在 VecselectType bit0 开启或 child 带 raster bit `10000000` 时要求活动选区，否则读取 owner indication summary。query 不检查 busy、runtime operable 或 child selected marker。因此 state0 raster 即使 global indication active 仍拒绝。Line/Vert/Temp/Ruler/Shape 的内部 worker 存在不等于这些 owner 单独通过公开 COPY query。

执行先统计全部 selected owner，再按 visible/selected/runtime-operable 过滤，跳过 Frame/Adjust 和原版 request 不相交情况。恰好一个 selected owner 时仅复制 selected visible child；再加一个 hidden selected owner 会改变计数，使首 owner 的全部 visible child 参与。原版零 child shell 后续会无保护访问 array[0]，重建版在发布前明确拒绝。

普通 selected-layer worker 不预激活指示，不清源、不做 reverse mask/source Optimize，也不记录内容历史。forward payload 沿原版栅格语义：

- FullPlane 复制完整物理图块，保留 present-zero、edge padding 和 alpha0 latent RGB；忽略 partial bounds/mask，不做 mode5 白色转换。
- Rectangle/Mask/VectorIndicated 按 selection carrier request、owner XY 和 child DPI 映射；保留既有 forward mask、destination Optimize 及物理块行为。
- partial actual32 mode5 将纯白 alpha 变0；actual64 保留 WORD alpha，包括白色。

packet 两个矩形保留完整 document-space selection request，不按 raster alpha/source extent 收紧。root/child 保持源顺序，current0 且仅首 clone selected。no-live Common subset 保留 flags、runtime operable、color、density、raw XY、name/geometry；typed position 变 `{0,-1,0}`，持久 `field_14` 变−1，owner mode 用 factory1，child mode 显式复制。

载荷准备后，在原始未切源画稿上恰好执行一次 `615390`，包括 worker 输出为空。它可改变 primitive marks、owner/plane summary 和 global indication，但保留 live selection 身份、普通 dirty 与已有 Undo/Redo。原始存档身份保留；尾刷新若改变持久标记，ExactRaw 资格仍可能改变，loaded raster 控制只覆盖指示内容未变的情况。重建版无历史发布会增加文档 preparation generation，这是运行时 currency 政策，不是原版历史。

## live 载体与 consumer

live COPY 沿 `61D410→61CB50(argC=0)`，不按 visible/selected 重筛，克隆所有 child 后归一首 current/selected。full Common 保留 typed position 及 owner/child mode，`field_14` 仍用构造默认−1。原来源 identity 与 clone identity 独立保存；packet 不带 explicit target、FloatingKind 或 live delta；移动后的 raw owner XY、tight bounds、capture frame 仍原样导出。

live COPY 不运行指示尾部，原 live pointer、document/selection/floating 时钟、历史和 dirty 均不变。导出 raster 物理 backing 与 document/live payload 独立；通过公开 `shared_ptr<Bytes>` 直接改动 packet 或源，均不互相影响。

`source_is_current_document` 只描述相对生产该 packet 的 Document 的来源，不是可跨文档比较的 identity。`prepare_plain_paste` 的 packet 重载明确走既有 foreign import，丢弃 local source membership，起始 delta0、无 target；`Document::paste_clipboard` 另按生产文档来源执行原生本地目标解析。foreign consumer 的准入、first-owner DPI retag、frame rebasing、content-selection 选项及 preview/storage 上限不变。已准入但为空的 COPY holder 不能作为普通画稿粘贴。

## 准备与验证

COPY 复用 selection-command frozen-source guard；live export 不发布 staged Document。packet/尾部准备后检查 source/floating bytes 与 identity、selection/mask mutation generation、application flags/global、attached 对象、grid/guide/path 及历史。stop、分配失败、非法输入、重入替换均保留源和已有 Redo。packet 构造在最终 guard 前完成，返回 shared pointer 不再分配。Document 与借用 storage 仍要求串行访问。

guard、packet、raw transfer、物理深复制及指示尾部共同核算存储与工作量，包含冻结源数据和临时载荷。map 容量在克隆前预留，map/图块遍历检查取消。物理复制按 byte 计 work；稀疏 FullPlane 仍为 present backing 付费。partial transfer 在物理块边界检查取消，不模拟原版 allocation/OOM 时序。

静态权威与锚点和[英文合同](../selection-copy-contract.md)一致：PaintMan `66E480` query、`674710` COPY、`672300` worker、`672050` factory clone、`60D840/60D4B0` Common copy、`61B4E0` holder、`61D410/61CB50` live clone；rcwCmn actual32 white-key、physical CopyAll 及默认 typed Length。

原普通栅格证书的 macOS arm64 验证：COPY direct 专项277项通过，相关 CTest15/15通过（212.09秒）。最后3个 query 控制在该 CTest 开始后加入，最终 COPY target 另行重跑1/1。focused build 还重建实际 `paintman_process` C++ consumer；执行命令与[英文合同](../selection-copy-contract.md#preparation-and-validation)一致。

覆盖七深与全部选区状态、mode5 FullPlane/partial、physical edge/A0/present-zero 独立所有权、metadata 默认与归一、hidden owner 计数、query/worker 差异、空结果尾刷、child DPI2×/0.5×、foreign import/最终落层、local/foreign live provenance、loaded raster ExactRaw、真实分配失败、seeded map/work 上限及末块 stop/selection/preference/source/live-byte 重入。另检查本轮 Markdown 链接与台账 marker。不执行原版、Windows、UI widget、真实数位笔、鼠标控制、系统剪贴板或打印机验证。
