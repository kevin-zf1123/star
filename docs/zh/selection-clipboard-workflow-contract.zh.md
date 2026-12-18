# 选择与剪贴板工作流

本文是[英文权威合同](../selection-clipboard-workflow-contract.md)的中文镜像。

PaintMan 窗口通过 Document 命令执行反选、扩展/收缩、Color/NotColor/ColorAdd/ColorSpace、选区转层、层转选区和选择层加减。COPY、CUT、普通 Paste、SelectPaste 与 ConvertPaste 使用常驻 typed 剪贴板。外部 QImage 是 8 位系统适配；Chart 保留独立文档控制器。

## 常驻剪贴板与 COPY/CUT

`SelectionCopyPacket` 独立克隆层及物理 raster 块。可选来源 identity 属于生产文档，不能由克隆 identity 替代。UI 保留 packet 和来源文档弱引用；替换系统剪贴板不会清空常驻 holder。源编辑与 holder 完成发布后才发出系统剪贴板通知，因此通知回调看到完整操作，并可继续编辑。

`SelectionCopyOptions::current_plane_only` 表示当前 LAYP context。原版 query 可在无活动位图选区时允许 visible current child；execute 仍先检查 selected/visible/operable owner 和 selected-child 规则，再限制 current owner/child。state0 raster 不生成可用 payload。query 拒绝与已准入空 packet 不同。

无 live COPY 消费现存 marks，不切源，末尾对原画稿刷新一次；live COPY 克隆全部 child，保留 raw XY/frame，省略 live delta，不刷新。普通 raster 细节见[选择 COPY](../selection-copy-contract.md)，PaintMono 合成见[Paint COPY](../selection-copy-paint-contract.md)。Pure/Vert、Paint/Select 与 Ruler/Shape 使用 typed transfer worker。Vert COPY 保留命中的完整 marked LC，并在私有目标执行补集 refinement，不把破坏性 CUT 的产物当作 COPY payload；Paint COPY 在源删除前结束。

Text COPY 独立于位图选区克隆完整参数 owner，但 current-plane-only context 不包含它。非空文字通过 options 显式提供 `TextFontBackend`，UI 自动提供。tight bounds 合并原请求及在 owner DPI 测量的 glyph/leader 几何；正面积原请求仍为 capture frame，否则使用测量范围。加载后的 native operability 仍控制 worker；Text 可 query 准入但无可用结果。未实现 Vanish worker 的空壳安全地返回准入空 packet，不重现原版不安全访问。

CUT 私下准备导出与源修改，然后发布单组历史；它消费原 marks，而不是 COPY 尾刷后的 marks。无 live Text 删除整个 owner，包括最后一个根层；其他族使用 cut transfer 和限定源内容历史。live CUT 导出后丢弃 floater，不写回目标。Undo/Redo 按原版 item 顺序恢复选区、源内容和浮动状态。

UI 分别持久化 `PrefInfo/CopyPaintAndLine`（默认1）、`PrefInfo/ShrinkSelectOnPaste`（默认0）与 LAYP current-plane context。COPY 不新增内容历史或普通 dirty；无历史准备可推进 runtime generation。

## 导入、目标解析与历史

普通导入深拷贝 holder backing，把 owner DPI 改为接收文档 DPI，并按 `oldChildDPI / firstHolderOwnerDPI * targetDPI` 重设 child DPI，从 delta0 开始。capture 任一边越出页面时，本地与外来导入均按 frame 左上角的负值重定位。不重采样 raster words 或 raw vector geometry。按内容生成选区使用现有[原生 helper](../paste-content-selection-contract.md)。

原生普通结算依次按同文档来源 runtime identity、允许复用的首个同族 owner、全新 typed owner 完整克隆解析目标；新 owner 保留 raw XY 加 live delta、WH、actual depth、DPI 和 native operability，既有目标才受 runtime-operability 写回门控。child 依次按来源 identity、原版可复用 family 谓词和新 child 解析。General、selection 和原版 specialty 在来源消失时需要新 owner；Text 始终创建新参数 owner。新 owner 保留完整 Ruler/Shape pools 与 child-list 语法。超过100个内部拓扑 item 仍保留在一个对外受历史上限约束的组中。

内容历史只拥有实际目标。Raster 回放保存物理 transfer 区域；结算改变尺寸/原点时同时拥有受影响 owner/child geometry。Vector Draw/Paint 使用持久 typed manager；extension 和 manager 不支持的 owner 使用限定 storage 路由。Float1 独立恢复常驻导入 payload。typed 回放保留 live Common 属性，并遵循原版字段复制掩码；原版不复制的字段不承诺 archive 字节相同。

普通 finalizer 不统一追加 indication refresh。选择命令按自己的顺序刷新最终选区；VecDraw、VecPaint 与 vector-layer movement 回放先恢复内容与 manager baseline，再刷新。Ruler/Shape 保留各自原版行为。工具首次执行记录 typed 内容，不追加新的全局刷新；Brush、Eraser、Fill、LINE、PLLN、Shape 和 Gradation 保留 performed/history-only/storage-only 门控。无 live Clear 即使粗略未命中也尾刷，并保持选区 state，不把2/3提升为4。

Paint212 的 materializer-only 变化若返回空 native damage，重建版采用有界历史修复。静态分析表明，原版非 NULL 零 RECT 可能保留指向捕获窗口外 MC backing 的 exterior-hole 引用，重建版严格校验的回放将拒绝该图。仅在实际 storage change 且 damage 为空时，历史合并前后 MC、LC、Region 和 Loop 的旧缓存 bounds，并继续传递非 NULL ROI；公开 damage 与 performed 不变。真正 no-op 仍保留原生零 RECT 及其 ±16 膨胀。这是重建安全策略，不是原版 runtime 对照结论。

矢量层移动的回放刷新也覆盖缓存扩容抵消 owner XY 位移、但 WH 或 raw geometry 实际改变的情况。

Vert 回放会把接收 child 的当前颜色重新赋给全部所属 LC，包括恢复 ROI 外仍存活的线条。

## ConvertPaste 与选择层组合

ConvertPaste 要求非空 holder、来源 context0 与当前 LAYP context0。对话框默认新图层，候选为 General 和 RasterIndicator；仅当前 owner 与全部 holder child 满足原版候选表时提供新平面。AddLayer/AddPlane、Select 与 Float0 原子记录于一组，取消不发布拓扑。

`Document::combine_selection_layer(subtract, label, stop)` 从当前 `10008000` child0 执行 SADL/SDEL。query 要求活动选区，execute 保留原版 family 门控。源只读，采用 canonical 单 child depth1 证书；在浮动结算前绑定 identity，随后记录 Select、结算内容和 mask 操作。

SADL 使用源 bit extent；SDEL 把旧 live bounds 平移 `liveOrigin - sourceOrigin` 得到源坐标请求。DPI ratio 小于1时不执行底层 transfer；至少1时截断为整数 factor。先把整个目标 offscreen 边界以 signed trunc 逆投影，再与源请求相交。每个命中源像素映射为 factor×factor 目标块，末尾不足 factor 的部分可被整块丢弃。SADL metadata 仍合并未缩放的平移 extent；SDEL 仅处理已有目标块，清理触及的零块；底层失败或剩余 extent 为空时保留旧 state/bounds。SADL 无源 extent，以及 SDEL 无非空剩余 extent 时仍记录选区历史，但跳过 indication 尾刷。发布前检查源尺寸、backing、padding、mask 分配与 work。

Expand/Shrink 对话框使用 `UseMmForTool`、真实 carrier DPI 及独立 `Data/SelectExpand` / `Data/SelectShrink` 值。准入的零半径仍记录选择命令；取消与过期接收者检查保留较新状态。

## 定向验证

`PaintMan` 与 `paintman_process` 生产目标在 macOS arm64 构建通过。定向 CTest 选择包含 32 个目标，覆盖新增 Document/QAction 工作流、COPY/PaintMono、颜色选区、双向选择层桥接、常驻与外部剪贴板、浮动捕获/写回、typed 历史和指示回放、七种矢量工具调用、图层移动、文档历史与预览。实际分为 30 项主组及 Clear/Fill 两项菜单组执行，32/32 通过。UI 测试使用 Qt offscreen。首次执行保留独立完整 wire/H 与 RGBA 断言；回放按 native copied fields、显式 intrusive-list 顺序与接收者当前属性校验。

```sh
QT_PLUGIN_PATH=/opt/homebrew/opt/qt/share/qt/plugins ctest --test-dir build/macos-arm64 --output-on-failure -j4 \
  -R '^paintman_(selection_clipboard_workflow|selection_clipboard_workflow_ui|selection_copy|selection_copy_paint|selection_color_command|selection_layer_bridge|layer_selection_bridge|clipboard|clipboard_ui|clipboard_paste_ui|selection_ui|floating|floating_paint_capture|vector_paint_history|vector_indication|selection_indication_history|selection_invert|selection_morphology|vector_brush_stroke|vector_eraser_tool|vector_clear_menu|vector_fill_menu|line_curve_tool|polyline_tool|shape_tool|gradation_tool|layer_move|layer_move_ui|layer_move_gesture|document_history|preview|menu_edit_ui)_contracts$'
```

## 证据与验证边界

原版依据为PaintMan6.6.0 Win32 ASM：COPY/CUT 为672300/674710，目标解析为671930，普通结算为61D8D0，ConvertPaste 为已恢复候选分派，选择层组合为675B10/675D30及5E8700/5E7BD0，Text frame 为61B790→6415F0。typed refresh 依据为 VecDraw44DEC0、VecPaint44F3F0 与 VectorLayerMove44CF80。这些是静态观察，不是原版运行对照。

准备过程冻结借用 raster bytes，在发布前检查文档/选区/runtime currency。嵌套选择准备与 typed 内容发布共享命令 ledger；helper 渲染保留其单独声明的消费上限。重建采用保守资源限制，拒绝不安全原版内存/layout 状态。公共 C++ layout 改变，消费者必须重编；CEL/DGA/PFF layout 不变。

行为验证覆盖生产 Document 与 QAction、真实 typed payload、holder WORD 保留与 native Get8 写回差异、本地/外来解析、CUT、拓扑 Undo/Redo、选择层缩放、Qt Text helper 和 CEL 保存重开。macOS Qt 字体替代不是 GDI 像素 oracle；Windows/macOS 原生系统剪贴板互通、原版执行/input 对照、打印机和物理设备仍归独立平台/runtime 验收。
