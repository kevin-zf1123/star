# 文件工作流合同（GAP-W02）

`can_export_swf`/`encode_swf`与实际`swf-export` CLI已完成单文档非UI SWF路线：首可见exact221/212根、纸张留白舞台、FWS4固定头/12FPS/白底单帧、Line二次边与raw宽度、Paint Border双侧solid/gradient、原版texture style0、顺序/去重与ID空洞。无匹配根不写，有根空几何仍写电影；全部生成后原子发布，源/history保留。Score独立全列时间轴已由`export_score_swf`/`score-export-swf`接通，覆盖两bank、CF06匹配、raw label缓存与逐文件atomic发布，见[Score SWF合同](../score-swf-export-contract.md)与[中文镜像](score-swf-export-contract.zh.md)。[CutFolder直接通道导出](../cut-folder-swf-export-contract.md)已接CF06顺序/12FPS的mode2电影；fresh package已接MN6/MNG与model binding clone、原始SXF复制、关联TSF/空CF06；Score过滤已接package双bank白名单；mode2 page.swf属原版无writer边界；普通raster页图及UI仍待各自实现，单文档行为见[SWF合同](../swf-export-contract.md)与[中文镜像](swf-export-contract.zh.md)。

英文权威：[File workflow contract](../file-workflow-contract.md)。本镜像记录同一行为与验证边界。

## 已交付入口

GAP-W02 文件工作流开发已完成。生产 Qt 菜单调用真实 Document、writer 和打印设备：Cel/image、Chart、SXF 打开/保存/关闭、全部保存、共享视图和退出；Score 新建/打开（40219/40144）、SXF 保存、CSV/TSF 另存；选区 LayerRevert（20011）、最近文件、关闭保存策略；组合撤销/重做（40227）；Cel/Score 打印设置（40264）、共享页面设置（40266）、页范围、份数、原生打印对话框取消与真实 PDF/打印输出。

EPS另有只读core/实际`eps-export` CLI，具备no-file与原子输出保护；其QAction和对话框仍不在上述Qt已交付入口内。见[EPS导出合同](../eps-export-contract.md)。

`FILE_CLOSE_SAVE_POLICY`、`WINDOW_NEW_SCORE_VIEW` 为重建控件，无新增原版 registry ID。`CommonElement::runtime_identity`、Document/Score 历史方向与新增 C++ 方法要求 consumer 重编；CEL/DGA/SXF/PFF wire schema 不变。

## 原版依据与重建策略

原版依据为 Win32 PaintMan 6.6.0 的静态函数与对应 ASM，输入为 `retas_win32/PaintMan/PaintMan.exe`、base `0x400000`。

- 恢复：43EF50、60DBB0、43A670；DPI/AreaMask/Copy/Blend：61F770、5E8860、5E8700、5E7120、5EAC70、CommonCopy3。
- 历史：450A40 与 manager+3c；Recent：4265B0、4267A0；关闭保存：46C5C0、525FF0、4859C0、4311B0。
- Score New/default/prefs：4F56B0、4F5910、4F59C0、4FBF80；writer：4FB4B0、4F9FB0、4FAA60。
- Cel 打印/Frame：447DD0、447F80、448620、6D63D0、6366D0、6357D0、637B40、6370D0、635FD0。
- Score 打印：5003A0、5003F0、500540–5012F0、501480、5020F0、502490、502800、502EF0、503680、503B40、5041B0。

重建采用原子文件写入和私有恢复候选：失败保留旧目标与 live 状态，不复现原版 CSV partial、TSF 失败删除、整幅重开破坏与未跟踪部分恢复。已映射 GUI 偏好通过[应用偏好适配](application-preferences-contract.zh.md)使用 native PFF，现代布局仍用 QSettings；[native 偏好 host](native-preference-host-contract.zh.md) 提供 ASCII 目录生命周期，以及 Shape、Polyline、Line、LineSmooth、Gradation、Stamp 和显式 BFIL item 叶的 native CLI 入口。每次 Close 原子替换其文件；LineSmooth 的基类与派生字段分别执行两次 Close。Native BatchSet接口另接Input1/Output2/BFIL23的root/list/item叶、压缩集合与逐叶Close。GUI owner、代码页和读取设置的工作流见应用偏好合同。机器相关的目录排序见 MNG catalog 合同。无定时保存、崩溃标记、启动恢复或后台恢复服务。

## 选区恢复

`DocumentFileState::saved_rasters` 把进程内 live identity 绑定到最近打开或成功保存文件的 root/plane ID。重排/history 保持身份；新建、导入、转换、foreign paste 的 sibling 分配新身份。成功普通 Save 更新绑定；失败和 ExactRaw copy 不更新。

命令要求 dirty、活动选区与 selected/visible/unlocked raster root。UI 结算输入、确认，并检查 owner、generation、selection、file binding；按原导入设置重读源文件。缺失 ID 跳过；不兼容 family、未解码/非 canonical storage、无效 mask 或算术原子拒绝。七深 1/2/8/16/24/32/64、跨深度和 mixed DPI 均已实现。坐标由 owner x/y 决定，child x/y 不再偏移。

Plane Common DPI/owner DPI 分别截断缩放每个 source/target 矩形边，terminal Copy 按 pixel offset 读取，不再次重采样。Raster DPI/selection DPI 独立按截断整数倍扩展 mask；低 DPI mask pass 不写，不完整末尾缩放 cell 排除。Mask clear 与 Copy ROI 可以不同。

源数据先复制到同深度 offscreen；partial Copy 会建立 typed tile 默认值，完整对齐的 absent32 block 保留物理缺席。源和 live 两次 AreaMask 都清理访问到的 backed tile，包括完整2位 tile 的 `byte & 0xaa` 规则；域外 tile 不动。32/64 destination 用 byte-normalized Blend（64源低8位丢弃）；低深度执行 Copy/old-behind/Copy。因此 mask 洞按 typed mixer 处理，不承诺所有隐藏 RGB byte 普遍不变。

准入操作发布一条保留选区的 history，包括像素相同的操作；无匹配/重叠不发布。Undo/Redo、共享刷新和保存重开沿 Document 执行。操作累计像素访问量，检查坐标是否有限和是否溢出。Opaque/未实现 decoder 仍归格式缺口，无静默 fallback。

## Score 文件所有权

真实 `ScoreEditor` 的两个曝光 bank 表格由共享 `ScoreDocument` 驱动；标签 CP936 编码最多8字节。Save、Save All、Print、Undo、Close 显式提交活动 delegate；全部保存先结算一个 owner 的所有共享视图，再判断 dirty。非末视图关闭不保存；最后视图和退出沿普通 SXF writer、generation 校验与 Save/Discard/Cancel 策略。失败/取消保留窗口和内容。

新建原版默认：48帧、总6层、24 FPS、Scene/Cut=1、FrameDisp=8、GuideLine=6、Page=144。接受后参数及 AddBGLayer 保存到 `Data/NewScoreDlg`；取消不改。QSettings 的 Scene/Cut 采用 SXF big-endian ScoreNumber bytes，并非原版 registry 的 little-endian 内存。未证实的第六 General setting 明确为0；已恢复的前五 setting 和七个 visibility 槽由 create 安装。

SXF Save 绑定目标、清 dirty、保留 history；重复打开激活原 owner；跨 owner 路径冲突拒绝。CSV/TSF 另存根据选定格式处理无扩展名输入，覆盖确认针对最终目标。成功后清 dirty，但保留原 SXF path、live 内容、sound binding 和 history，符合4FB4B0；不等于无状态 CLI export。两扩展均排除 Recent，失败/取消不改 baseline。

`make_tsf_score` 实现无 CutFolder host 的独立4F9FB0分支：720×540/72 DPI 默认、完整 Derived holds/name、Scene/Cut、direction、FPS/guide、完整5600 families，支持CP936、archive CR展开和跳过DBCS的曝光后缀。原分支不读取 Primary/Voice/Sound/FF07，省略这些字段属于原版转换规则。旧 ASCII scaffold CLI/API 不变。fresh直接SWF package已接原始Score/输出根关联TSF与SXF原字节复制，见[CutFolder SWF合同](../cut-folder-swf-export-contract.md)。Score过滤已接package；mode2 page.swf的无writer负边界另见该合同，普通raster页图及其余项目/UI流程仍属F02/F03/W13各自范围。

[CutFolder 管理文件 API](management-file-contract.zh.md) 提供 `.mng` 原始记录、native 首 tag 查询和按字节位置编辑，以及原子 headless 创建/复制/编辑 CLI。调用方显式提供值时可写出完整 tag0–8 管理序列。[CelFolder API](cel-folder-contract.zh.md) 提供 CF06 raw transport、native ASCII 投影及子目录刷新，通过 core/CLI 在 Open/显式 Close 写回。[MNG catalog 接口](mng-catalog-contract.zh.md) 接入 mode2 发现/排序及显式 native BatchSet Output 环境规范化，包含 CF06 副作用。[MN6 档案 API](mn6-archive-contract.zh.md) 提供完整 CT06 raw transport、显式资源标签默认值和 headless copy/info/create。[新根 owner](cut-folder-root-contract.zh.md)通过 core/headless CLI 创建原版目录布局并保存 MN6/MNG。[已有根 loader](cut-folder-root-load-contract.zh.md)接入 MN6 优先准入、MNG profile2、runtime 投影、portable model binding 和 thumbnail 自动写回。[持久子目录](cut-folder-children-contract.zh.md)提供 masked 展开、owner 复用及可重试 CF06 Close；[根引用 manager](cut-folder-root-manager-contract.zh.md)提供 acquire/release 复用和最后 release 发布，两者均有 headless CLI。Catalog 文件执行和 runtime Shell/alias provider 仍独立。

## 最近文件与关闭策略

成功 Save/Save As/copy、raster export、非空 Chart 关闭提升 Recent；New/Open/点击Recent/失败/取消/打印不提升。Cel/image、Chart、SXF、SCS/CPF 接真实 owner；palette import 不绑定路径。缺失目标仅移除选中项，存在但不支持的目标保留。

新插入排除TSF/CSV（忽略大小写）、提升首个相等项、旧数量恰为10时才淘汰末项。相等比较去尾部反斜杠后case fold，不canonicalize。QSettings 用 `AppPath/RecentPathCount` 与偶数标签RecentPath0/2等，启动保序/重复，遇缺失label停止，不自动打开。上限4096；满载不会让已提交保存失败。正常退出写count及live labels，不删除旧不可达label。Unicode case fold属于重建适配。

AutoSaveCel/Score/Chart 默认signed0，非0只在dirty最后视图、非空现有可保存路径时普通Save；干净/非末视图不提示。未命名、目标缺失/不准入则正常提示。Quit对owner去重，拒绝过时批准及后续modal创建的dirty/pending Score，含常驻Chart处理。

## 打印

共享PrintWorkflow持有printer/page，页面设置只发布接受的临时参数。Cel保存fit/实际大小、五个位置、family排除；Frame未勾选存40001000；取消写回载入值、不接受修改。打印使用已结算的冻结数据，不改文件、dirty/history或Recent。

Cel沿complement-of-white compositor后绘Frame：外框、40点圆角safe area、6个registration marks，线宽1输出像素。颜色取原Frame色高字节；helper alpha64走native behind mixer。safe inset来自BaseInfo长度10..13，radius .25cm，marks .5cm。family排除有效。Text/Adjust和证书外矢量缺renderer时完整输出拒绝（GAP-V10），不漏画后假报成功。

认证General、普通Text/Indication、actual32/64 Line/Vert-Line/Temp/Paint/Select/Ruler/Shape、Frame及安全Adjust图采用[CPU/QImage打印合同](text-font-backend-contract.zh.md#纯text-cel打印图像)，Color与显式LayerPalette保留各自原版终端。私有vector cache保留完整fresh-load白A0物理块、实际深度成本、saved geometry/材料证书、child可见性和null规则；内容逆序且owner2/4不停栈，Text使用target-DPI零placement mask，Frame另作正序visibility/final-output1px postpass。Raw补色RGB保留至纸面finish，字体/Frame/source/cache/QImage共同核算存储和工作量并检查取消请求。原版AA选择、动态partial-cache历史、device缩放和runtime像素独立。

[NotPrint span](text-font-backend-contract.zh.md#notprint保留原始source索引)最多4096个完整owner family，QImage直接传既有设置，不删除或重排源层。完整Adjust预绑定包含被排除owner，排除Adjust不删除效果，排除nonAdjust仍消费one-shot restore；被排除vector完整cache准入后省略输出/LAYP选择，可见Text decode payload而不字体，Frame不生成segment plan并选先opaque后缩放，保留Frame仍在未finish内容缩放后画线。完整family、重复/未知及全排白纸遵循有界现代集合语义。

Core字体可用时选择Qt Text producer；关闭字体的Color且仍有Text/Indication时保留legacy显示cache fallback，非空列表排除全部Text family可用None core。显式LayerPalette使用认证路线或拒绝，producer错误传播，其他source域保留既有Color fallback。不改UI控件、原生格式或持久设置布局。

std::find有界family查询是明确现代修复。原版448620只读NotPrint首项，非匹配后不推进或检查abort而循环（ASM116048–116059、PE448698字节确认）；非空终止域只证全部primary owner匹配首项，不宣称原版具备重复/未知/完整列表集合语义。原索引、完整Adjust绑定及逆序内容/正序Frame独立保留。

Score设置保留原拼写 `Data/ScorePringSettingDlg/{ScorePrint3Sec,ScorePrintAllFrame}`。g为普通ceil(layers/8)或三秒ceil(layers/16)；每页144g或72g帧，普通分两栏各72g，三秒一栏。AllFrame画完整nominal尾页空格，否则止于实际末帧。source bounds高度仍为301+22×72g，不翻倍；6层时普通1351×1885，三秒1316×1885。

页眉有Scene/Cut后缀、秒数/余帧、页码/总页数、direction；独立Score无CutFolder title。Primary/Derived分栏26单位宽、22行距，按原版circle/filled-circle/cross与hold线绘制。Voice只读6字节；Camera本来就是批注空格，含秒/guide线。Arrow/Text/FadeIn/FadeOut/Overlap五类Motion和Pencil按native lane visibility、frame/layer坐标、clip、BGR颜色绘制；Text字号为point。Qt字体替代、GDI端点像素属于独立runtime验证。

份数由driver支持或重复页面；Score可选择页范围，起印/分页/结束失败和取消均报告。默认painter origin已位于可打印区左上。实体driver、Windows spool、原版像素/x87/font、精确UI外观尚未验收。

## 验证

File Workflow专项覆盖真实MainWindow、QLineEdit delegate、共享全部保存、SXF/CSV/TSF真实I/O、mixed-DPI/跨深度恢复、Frame像素、Score布局/批注像素、设置、失败/取消、关闭/退出、macOS原生打印对话框取消及PDF。相关专项覆盖history、native ordinal、conversion、geometry、floating、preview、resource、Chart、Score/CSV/TSF/objects及production UI。

`--print-fixture`与`--score-print-fixture`使用相同 production renderer，供 PDF 页数、栅格位置与版面检查。实体 driver、Windows spool、原版像素及字体验收仍独立。

## 图像文件框偏好

图像打开框消费native OpenFilePreview；有缓存时无需解码CEL/DGA正文。Save As接受后将SaveFileWhiteBack保存到文档文件状态，后续Save复用；native/plugin gate取决于AppColor/UseAlpha，与RasterExport148休眠的WhiteBack不同。StandardImage白底保留Shadow排除与可见11001000规则。详见[应用偏好生命周期](application-preferences-contract.zh.md#已接入的-owner-与交互)。
