# PaintMan 功能与操作复刻计划

矢量坐标路径按caller区分document/owner/mask DPI，使用原生fresh Temp、实际source-copy矩阵及独立cache显示/direct image终端，见[坐标与拓扑合同](vector-coordinate-topology-contract.md)。Eraser C++包新增实际mask DPI，CEL/PFF格式不变。

`can_export_eps`/`encode_eps`与实际`eps-export` CLI已补齐EPS非UI导出：首个可见exact Line221/Paint212根、已存框及负原点归一化、六child alias、原始成员/plane顺序、WORD RGB、raw Scale平均宽度和普通fill/stroke语法。空页不写文件，源/history不变，完整生成后原子发布并保护同文件/失败输出；不是原生Windows直接截断写入。EPS QAction/dialog仍缺；SWF单文档、CutFolder多通道与Score sidecar的范围分别见后续条目。见[EPS Export Contract](eps-export-contract.md)与[中文镜像](zh/eps-export-contract.zh.md)。

`can_export_swf`/`encode_swf`与实际`swf-export` CLI已完成单文档非UI SWF路线：首可见exact221/212根、纸张留白舞台、FWS4固定头/12FPS/白底单帧、Line二次边与raw宽度、Paint Border双侧solid/gradient、原版texture style0、顺序/去重与ID空洞。无匹配根不写，有根空几何仍写电影；全部生成后原子发布，源/history保留。Score独立全列时间轴已由`export_score_swf`/`score-export-swf`接通，覆盖两bank、CF06匹配、exact marker/cache、首Frame舞台与逐文件atomic发布，见[Score SWF合同](score-swf-export-contract.md)与[中文镜像](zh/score-swf-export-contract.zh.md)。CutFolder直接mode2四通道已由`export_cut_folder_swf`/`cut-export-swf`接通，按CF06顺序输出12FPS电影，见[CutFolder SWF合同](cut-folder-swf-export-contract.md)与[中文镜像](zh/cut-folder-swf-export-contract.zh.md)。N19新增`export_cut_folder_swf_package`/`cut-export-swf-package`，完成fresh输出MN6/MNG clone、model binding重绑、原始SXF复制和可选关联TSF/空CF06生命周期。RegistedScore/EnableScoreLayer已接独立白名单门、raw8 label与无Score绕过；mode2 ScoreImage在随附registry无兼容page.swf writer；普通栅格Score页输出已接`export_score_pages`/`score-export-pages`，显式布局、源关联标题、native绘图命令、144DPI栅格/CEL-PNG写出与保存失败继续见[页图合同](score-page-export-contract.md)和[中文镜像](zh/score-page-export-contract.zh.md)；Qt字体/GDI像素与UI验收独立。

工具参数菜单、LINE/CURV 与 SHAP 的独立 provider、控件约束和已映射字段的 native PFF 持久化，以及 `EDIT_CLOSEFILL` 的实际选区执行见[英文合同](tool-option-contract.md)与[中文镜像](zh/tool-option-contract.zh.md)。这些参数入口与 LINE/SHAP 的绘图消费迁移分开记录；后者仍由 GAP-T06 跟踪。

图层与平面的 New、Convert、Setting、Merge Same 入口、参数与历史见[英文合同](layer-plane-workflow-contract.md)和[中文镜像](zh/layer-plane-workflow-contract.zh.md)。New Cel/New Layer 提供九种已建模 family 与精度；两级 Setting 派发 Text、Frame、Vanishing Point 与 Adjust 专用参数编辑。Adjust 新建提供 1/2/4，载入的八种参数 helper 均可编辑及保存重开，六种无参数 Setting 成功返回；Contrast/Level/Tone表型渲染、identity和不安全helper拒绝见[Adjust渲染合同](adjust-render-contract.md)与[中文镜像](zh/adjust-render-contract.zh.md)。转换／合并支持 mixed-DPI、专用线稿与矢量 materializer、已知引用重映射及原始 suffix 保留；路径类型过滤、Alpha reset 和缓存范围行为见合同。

滤镜的 13 个后端 kind 在 direct/setup/repeat 中消费实际矩形或 mask；固定卷积与32位Unsharp使用完整源邻域，64位Unsharp按实际零返回getter计算中心值/邻域点数，AutoContrast 保留转置统计、普通行构表与缺块物化，Dust 保留 carrier 矩形及先裁分量 mask 再选邻色的顺序。同 DPI 32/64 位执行、preview、worker 和 history 见[Filter Selection Contract](filter-selection-contract.md)及[中文镜像](zh/filter-selection-contract.zh.md)。普通RGB24 Contrast/Level/Tone提供core/Document API，保留第四物理字节门控、mode4邻字节/padding写入、缺块拓扑与原子失败，详见[RGB24合同](filter-rgb24-contract.md)及[中文镜像](zh/filter-rgb24-contract.zh.md)；1/2/8/16位保留这三种原版worker的直接失败。AutoContrast的24/32/64位core保留转置坐标、typed越界色、observed表项、原版区间/阈值与AX窄化，统计先物化全部缺块，透明存储变化也可发布一条history；见[AutoContrast合同](filter-auto-contrast-contract.md)及[中文镜像](zh/filter-auto-contrast-contract.zh.md)。四种固定卷积的1/2/8/16位成功内容no-op及RGB24 identity copyback、选区前左上白块物化与物理末样本安全拒绝已接core/Document，见[固定卷积低位深合同](filter-convolution-low-contract.md)及[中文镜像](zh/filter-convolution-low-contract.zh.md)。HSV在24/32/64位core/Document按原版六sector及逐步binary64顺序处理完整BYTE/WORD存储RGB，包括零alpha，保留alpha/p3且不按mode4/5门控；非空范围补齐左上typed白块，见[HSV合同](filter-hsv-contract.md)及[中文镜像](zh/filter-hsv-contract.zh.md)。[Unsharp](filter-unsharp-contract.md)的七种canonical深度core/Document已接：1/2/8/16/24位保留内容并在非空范围补齐typed左上块，32位使用完整BYTE邻域，64位按实际零返回getter计算中心WORD/邻域点数；两种RGBA都使用raw阈值、处理透明RGB并物化选中输出块，见[中文镜像](zh/filter-unsharp-contract.zh.md)。普通13种Document驱动均已接native目标遍历、mixed-DPI及Boolean history；RGB24菜单/采样视觉属于UI接入，Gaussian Adjust实时binder/cache状态仍见W08。

普通[Gaussian低位深](filter-gaussian-low-contract.md)已接core/Document的1/2/8/16/24位identity与最终复制存储：左上单侧256扩边、1/2/8位部分页面边缘块、16/24位完整复制范围及1/2位末行NextY尾块均按静态路径实现，mask位和mode4/5不门控；`DocumentData` adapter仅当前plane发布，BLUR工具保留独立no-op，见[中文镜像](zh/filter-gaussian-low-contract.zh.md)。普通[Gaussian文档驱动](filter-gaussian-document-contract.md)已接七深query/marked driver、mixed-DPI carrier页与未缩放bbox、独立raster DPI半径、原坐标mask、RGBA完整复制范围及32位末NextY backing；普通公共窗口和cached逐child窗口分别记录typed ROI history，正常false部分发布及缓存1219接受独立于像素变化。菜单后端和repeat已路由到该Document入口；采样/live视觉与原版像素仍单独记账，见[中文镜像](zh/filter-gaussian-document-contract.zh.md)。普通[Contrast文档驱动](filter-contrast-document-contract.md)已接24/32/64位fresh BYTE表、高BYTE写回与低byte清零、入口00 backing、逆向Common-DPI逐像素选区及原carrier mask、normal-false当前child恢复和typed普通/cached history；1/2/8/16保留正常false，前序写入和preBind dirty独立保留。菜单direct/setup/repeat后端已接；采样视觉与原版golden独立，见[中文镜像](zh/filter-contrast-document-contract.zh.md)。

普通[Level文档驱动](filter-level-document-contract.md)已接24/32/64位四张fresh BYTE表及master[channel]组合，复用入口00 backing、逆向Common-DPI选区、marked遍历、normal-false恢复与typed普通/cached history；共享数值builder保留high锚点、非零low端点及乘存储倒数的gamma顺序，64位普通worker按高BYTE写回并清零低BYTE。菜单direct/setup/repeat后端已接，Chart/Adjust消费者与采样视觉保持独立，见[中文镜像](zh/filter-level-document-contract.zh.md)。

普通[ToneCurve文档驱动](filter-tone-curve-document-contract.md)已接四张fresh BYTE表、master[channel]组合、64位高BYTE写回与低byte清零、marked driver、inverse Common-DPI选区和typed普通/cached history；Spline保留先斜率后乘法、逐局部样段含端点/零距离写入及后写覆盖，Bezier保留1024样本最后写入和直接尾填。局部网格未写入的Spline表项按重建确定性策略置零，不能计为原版像素oracle；32点上限有独立数值回归。四组动态控制点在分配前冻结，默认记录分配失败按异常传播；外部载入5..10点Bezier已接BYTE表及Adjust载入/保存/渲染，独立完整WORD仍按四点栈容量拒绝；菜单后端已接，Chart/Adjust与采样视觉独立，见[中文镜像](zh/filter-tone-curve-document-contract.zh.md)。

普通[AutoContrast文档驱动](filter-auto-contrast-document-contract.md)已接A5 query/current mode4限制、P4 marked执行、全源转置统计和observed表、64位完整WORD、逆向Common-DPI选区及typed普通/cached history；低1/2/8/16位与空最终矩形均先私有统计再正常false恢复，保留前序成功child和preBind dirty；非空矩形的全零mask仍成功并保留统计backing。Direct/repeat后端已接，无Setup，采样视觉与原版golden独立，见[中文镜像](zh/filter-auto-contrast-document-contract.zh.md)。

[ColorBalance](filter-color-balance-contract.md)的24/32/64位core/Document已接原版倒数乘法与gamma顺序、完整WORD、阈外有限参数归一化、零alpha的RGB转换、mode4/5及keep标志无门控、typed左上物化和RGB24末物理字节原子拒绝；1/2/8/16位保留原版直接失败，见[中文镜像](zh/filter-color-balance-contract.zh.md)。

普通[七深Dust](filter-dust-contract.md)的core/Document保留有序扫描线、报告矩形内visited、原图/邻居读取物化、typed谓词与默认色、R低位unsigned投票、WORD绿色字节筛选、实际mask块Optimize、companion游标及PX截断。无缓存Document入口已恢复独立query/marked driver、全部子项prebinding、mixed-DPI逐worker ROI及独立carrier比例；正常false保留前序写入和全部binding dirty而不新增history，取消或异常拒绝保持原子性；Applied按worker Boolean记录typed ROI item，包括无写入和空binding item。History使用child0映射的公共窗口，保留范围外存储与身份；native dirty由Save清零。非交互repeat已接此入口，见[中文镜像](zh/filter-dust-contract.zh.md)。[活动DUST工具](filter-dust-tool-contract.md)共享该扫描线/存储内核，marked-only及query/execution busy差异、mixed-DPI正向cell、partial-carrier Optimize和正damage语义已接；native ROI history及storage-only/dirty-only发布已接：仅正damage记录一个typed ROI item，回放保留ROI外backing；storage/dirty-only结果保留Undo/Redo并置位plane dirty，Save清零。普通Dust的cached-preview接受已接opaque baseline token、无preBind准备及逐child typed ROI history，状态1/2缓存也按1219提交；关闭预览保留无缓存策略，私有候选取消/异常不发布。采样/live视觉预览属于独立UI范围。普通[HSV、ColorBalance与Unsharp驱动](filter-color-document-contract.md)及[四种固定卷积驱动](filter-convolution-document-contract.md)提供mixed Common/raster/carrier DPI、marked遍历、逆向逐像素选区、低深成功/false及typed普通/cached history；这使全部13种普通后端kind共用Document协议。其中文镜像分别见[颜色驱动](zh/filter-color-document-contract.zh.md)和[固定卷积驱动](zh/filter-convolution-document-contract.zh.md)。

[`prepare_raster_export`](raster-export-contract.md)与真实`raster-export` CLI构建独立32位CEL/DGA导出文档，消费完整栈Adjust表后执行类别、裁剪、尺寸及bitmap/vector采样，保存重开后可由`render`生成PNG；源文档不变，失败不替换已有输出，见[中文镜像](zh/raster-export-contract.zh.md)。普通RGBA预览和native输出按原版分派跳过不同child DPI，不使用通用重采样。Gaussian Adjust已附文档时的live选区/保留table-cache分支尚未建模，W08因此保持开放；归档内不安全helper的拒绝不等于该live分支实现。

## 当前功能合同

当前功能实现以 macOS headless C++ core 和 production CLI 为主，未完成的 API 不按可选入口数量计为完整复刻。工作目标为 PaintMan 6.6.0，即可核查的原版静态资源版本（6.6.0.0）。本文记录当前行为、调用方法和能力边界；原版运行时与 UI 交互结果单独认定。

当前缺口以[当前整体审计](paintman-gap-audit.md#当前整体审计)台账为准，每项列出 ID、优先级、状态、代码定位与验收条件。活动工具入口为 29/34；入口数量不代表功能完成率。

INVERT 菜单对同 DPI decoded 32/64 位 raster 使用真实选区 mask，保留 Alpha、洞与外角；不同 DPI 活动选区拒绝，空 mask 不增加 history/dirty 或清除 Redo。详见[INVERT 选区合同](paintman-gap-audit.md#invert-选区合同)。

PNCL/BRSH/ABRS/ERAS 光栅笔触的当前合同见[Raster Stroke Contract](raster-stroke-contract.md)。四个工具在 decoded canonical 1/2/8/16/24/32/64 位 raster plane 上各用一个捕获会话：BRSH/ABRS 由各自 provider 配置 spacing、pressure、fade、repeat、AA、Sampling 与参考色 MaskMode（`writeback_mode_raw` 是内部 renderer 配置，不是对话框字段）；PNCL 使用固定 1px packet，没有 Sampling 或 MaskMode，preview seed 与最终写回色分开；ERAS 在 mode4 下只擦当前 plane，否则擦除选中、可见、busy≠1 的兄弟 plane，无约束单目标走 direct，多目标或带约束单目标（含 AlphaOnly）走 deferred mask 与普通清除。只有主键 release 结束笔触，右键 release 不发布，中键 release 只结束平移。按视图开启的 Ruler/Guide/Grid 约束在原生 raw packet 阶段处理，AlphaOnly 与 white-key 目标按各工具的原生颜色路线写入；文档、layer 与 plane DPI 可不同，颜色 copyback 不拉伸 coverage，ERAS area mask 只做整数倍扩展。预览只属于当前视图，release 无净变化时不记 history，否则所有目标合成一条 `PreserveCurrent` history。CEL/DGA/PFF 格式不变；`RasterStrokeRuntime`、`RasterStrokeSession` 构造函数、`SnapSettings` 等公开接口变化要求 C++ 调用方重编。opaque/未解码与非 canonical 色序仍拒绝，原版无写入分支保留；原版 runtime 像素、设备与平台验收仍缺（GAP-T03、GAP-P04）。

C04 提供 `Document::trim_document()`、`change_image_size()`、`change_image_resolution()` 与 `trim`、`image-size`、`image-resolution` CEL/DGA CLI。Trim 输入 helper rectangle、carrier origin 和 query state；Image Size 输入两个 typed lengths 与 1..10 placement；Image Resolution 输入显式像素尺寸、DPI、resample 开关与只做持久化的 dialog Lengths，不由 dialog Lengths 推导像素。三者共用候选副本原子发布：成功后清空两向 history 与选区/浮动 helper 并置 dirty，失败、取消或源状态过期时不提交浮动前置阶段。Raster crop 与 resolution 覆盖 11 个 raster roots、9 个 plane families 和七种 canonical normal offscreen depth；resolution 对 depth1 使用 mode0 整数多数表决，其余深度使用 identity、Half/Quarter 与 binary64 面积表。Frame/Text 保留各自位置规则；Line/Temp/Vert-Line、Paint/Select、Ruler、Shape 矢量 owner 的全部 live pools、Border、Gradation/Texture material 与 Ruler/Shape extension 字段随几何变换，几何准入独立于渲染准入。只改元数据的 Resolution 请求同样置 dirty 并清空 history。没有 Canvas/UI helper lowering 或交互式 Resolution 对话框联动。详见[Document Geometry Contract](document-geometry-contract.md)与[Resolution Raster Contract](resolution-raster-contract.md)。

C04的整页MIRROR/ROTATE现有native worker已由公开CLI aliases接通，覆盖全部准入owner和七深度，保留selection/inverse history；旧整幅raster替代仍仅在UI菜单。GrayView已实现首11001000 owner/首companion的typed query与cached token写入，flags[1]为0/100，实际ordinary renderer消费真值，显式CEL/DGA保存且无dirty/history。TRNS四个public命令已接query/Handled、fresh Reverse自动Accept及active模式重建，native/friendly CLI沿用同DPI normal32/64准入，见[Transform命令合同](transform-command-contract.md)与[中文镜像](zh/transform-command-contract.zh.md)。Fit Camera Frame已接首Frame并集、旧页扩容、all-root局部裁剪、多Frame origin、清历史与native/friendly CLI，见[Fit合同](fit-camera-frame-contract.md)与[中文镜像](zh/fit-camera-frame-contract.zh.md)。Paper Setting已接三阶段原子候选、native/friendly CLI及按源格式写出且不覆盖的备份，保留当前encoder准入，见[Paper合同](paper-setting-contract.md)与[中文镜像](zh/paper-setting-contract.zh.md)。MovePlane已接首Paint owner/last companion、full/rect/mask、七深及跨深Copy、DPI往返取整和全部eligible plane的typed ROI history，支持native/friendly CLI，见[MovePlane合同](move-plane-contract.md)与[中文镜像](zh/move-plane-contract.zh.md)。UI接线独立；详见[命令合同](page-command-contract.md)与[中文镜像](zh/page-command-contract.zh.md)。

Canonical CEL/DGA保存对1/2/8/16/24/32/64七种normal raster offscreen统一执行原生storage Optimize，未编辑的plane也包括在内：按各深度的逻辑样本判定整块256x256 tile为空时删除整块，不改写保留tile的字节，因此隐藏通道与物理padding在保留tile中继续存在。`Document::save()`成功后把优化后的tile拓扑安装为live文档；ExactRaw仍是独立的字节导出分支，不做Optimize。GRAD、BFIL报告的alpha为零处隐藏RGB变化描述的是保存前候选，保存文件可能不含这些tile。规则见[Native Storage Optimize Contract](native-storage-contract.md)；specialty offscreen、外部reader与完整原生格式parity不在其中。

`StampTool` 与 `FloatingTransformSession` 已提供 headless core 和 production CLI，接口与数据所有权见 [Stamp Tool Contract](stamp-contract.md) 和 [Floating Selection Transform Contract](floating-transform-contract.md)。这些实现没有接入工具面板或 Canvas UI；STMP、TRNS 仍不可选，工具入口维持 29/34。Stamp 当前的source与target均支持canonical 1/2/8/16/24/32/64位raster（原生逐深度getter/writer；低深度source要求实际使用样本有已存在tile），target模式为Normal/AlphaOnly/white-key，并支持Pattern 0 square与Pattern 1 integer circle、Pattern 1 hardness/Gaussian、独立size/opacity pressure flags、pixel/millimeter width、位图选区裁剪、非零MaskMode live target predicate，以及显式的owner/plane DPI映射。Opacity mode 5仅实现bounded white-key profile；vector、非normal family、原生缺失source分配路径、UI手势和原版完整parity仍未实现。深度矩阵、writer阈值与保存时Optimize边界见[Stamp Tool Contract](stamp-contract.md)。TRNS 只接受 local General same-DPI normal 32/64 payload 与显式选择或既有 local floating payload；foreign、vector、ruler、多 DPI 和显式拓扑分支不支持。纯 translation packet 可用于 preview，但没有对应 CLI 操作或独立 Document translation controller。两者均不宣称完整 PaintMan parity。

LINE/CURV 现有 headless provider、material projector、raw seed/taper producer、integer-circle consumer 与 document session，并由 `paintman_process line` / `curve` 调用。输入点使用 owner-local 1/16-pixel 单位；支持有界 same-DPI normal 32/64 raster 子集、单位宽度和入口/出口 taper。LINE 的现有 UI 仍使用旧通用 raster 路径，CURV 两阶段工具 UI、pointer/view lowering、预览与 native constraints 尚未接入；二者都没有新增可选工具入口。接口、采样与原子写入边界见[LINE/CURV Core Contract](line-curve-contract.md)。矢量目标（普通Line/Vert-Line owner的Vert-Line子plane、Paint/Select的Border-owned pure Line）由同一API与session写入持久Line图，`apply_line_curve_selected`与显式packet session支持state2–4选区；见[Vector Tool Output Contract](vector-tool-output-contract.md)。

PNG 写出支持 `None/Sub/Up/Average/Paeth` 五种单选行过滤器、`Software=RETAS` 文本块、默认 zlib 编码，以及满足条件时的 16 位 RGBA 输出。选中 16 位导出时，host 会把文档渲染为 64 位 PNG 输入，因此 32 位原始画稿也能导出 RGBA16；这不会改变画稿自身深度。codec 仅在输入为 64 位且选项启用时写 16 位。macOS pHYs 采用两步换算 `(dpi * 100) / 2.54` 后截断；例如 `37.541199999999996` dpi 得到 1477 pixels/meter。原生 Windows 源码使用 literal `39.37007874015747` 相乘，这是静态实现事实。进度界面由普通 guarded `QDialog` 与 `QProgressBar` 构成，并显式泵送事件；当任一尺寸大于 4000 时，每 100 行在行物化阶段检查取消，行过滤及压缩阶段不检查。Export、Save As 与后续 Save 共用并保存 filter/16-bit 偏好，取消或过期文档状态不会发布部分结果。

Edit > Line Correction 下的 `EDIT_AIRBRUSH`（“柔化边缘”）仍是独立的单次图像菜单操作；该菜单的原版交互验收尚未覆盖。ABEF 的 headless multisample core 支持普通、标记、可见、同 DPI 的 32/64 位目标；至少两个点击点，各点冻结一个颜色样本，移动输入不增加点，nudge 平移整组点，remove-last 同时移除点和颜色。会话取消或捕获目标过期时丢弃暂存状态；求解成功后通过一次 Document history 发布，并可保存、重开 CEL。选择洞不会阻断颜色连通区域传播。目标能力是当前 core admission 子集，原生 query gate 尚未完整验证。ABEF工具面板/Canvas UI尚未接线；其他工具的新增入口使当前可选数为29/34。

`EDIT_AIRBRUSH` 默认毫米/像素半径分别为 1 mm 与 10 px，并保留两套独立偏好。光栅分支使用目标快照与版本/画布就绪检查，按实际访问范围核算像素和图块。矢量分支独立检查存储与工作量能否表示，见[矢量合同](vector-airbrush-effect-contract.md)。结果以算术均值颜色计算并在候选完整后原子发布。菜单原版交互验收尚未覆盖。

Paint/Select owner（`0x21200000`/`0x20800000`）的typed codec保留六组base/face pools、Border section、记录顺序、raw payload与suffix。Document composite在同一AA2 scratch中按plane逆序绘制Face与非空Line/Vert-Line sibling：Line使用LC记录自身的颜色与保存的LC/MC四比较门限；Face支持固定linear/quadratic轮廓上的solid、active Type1/2 gradation与embedded texture（密集canonical 1/32/64-bit tiles、repeat/clamp地址模式，按实际AA2查询区间采样）；派生像素不写入`Plane::raster`。投影前先检查完整owner（含隐藏sibling与Border）的Vertex/SC互逆邻接与所有权。生产Face消费者按原生成员顺序执行扫描线，保留内部边的Region查询与无点块行为；零面积outer、内部闭环、quadratic分支、antenna、多根混合边界、交叉/重叠、嵌套与越界holes均走结构准入及有界native渲染。公开简单轮廓证书API仍提供独立的严格几何保证。完整合同与证据边界见[矢量坐标与拓扑合同](vector-coordinate-topology-contract.md)及[中文镜像](zh/vector-coordinate-topology-contract.zh.md)。AA1 direct API只支持solid coverage-mask；纹理32位边缘使用单pass byte writer，64位使用DWORD算术。稀疏/空纹理、无效ownership/结构、数值溢出或不匹配metadata保留原档与preview，图像导出拒绝不完整文档。原版auxiliary-mask与非空texture runtime像素golden未验证。详见[Vector Paint Contract](vector-paint-contract.md)。

Ruler与Shape owner现可从CEL archive直接渲染：Document composite、单像素查询与`paintman_process render`在同DPI normal 1x/2x 32/64上下文中生成临时像素，不写回archive或`Plane::raster`。Ruler按plane逆序、member正序绘制保存的open/closed Line与F32采样圆，每个物理块从Common.color起算，命中LC外框的Line会改变后续圆的材质；Shape每个member先画Line再画Region的第一个Face，支持solid、gradation与内嵌texture材质，1x逆序合成、2x正序逐项flush。两者读取保存的kind0..4端点描述符、kind1 body trim、固定/可变宽度与retention位，沿用原始LC/MC/Region门限，不重建编辑器拓扑。Shape/Ruler Line仍拒绝跨Model attachment；渲染时不做编辑器描述符重建；非normal上下文与原版x87像素golden仍缺。详见[Stored Vector Owner Rendering Contract](vector-owner-rendering-contract.md)。

Line（`0x22100000`）、Vert-Line（`0x24400000`）与Temp（`0x20000200`）owner共用保存端点描述符的native stored投影（只读`flags & 3`，接受Vertex互逆邻接的跨Model共享端点）：Document RGBA composite按plane逆序、1x逆序/2x正序遍历LC并逐plane flush一次，使用保存的LC颜色与原始四比较LC/MC门限，支持open/closed链、vertex-line plane与kind0..4描述符。正式Line与Vert-Line另在Preview中生成原生normal显示缓存：每个plane渲染真实8位覆盖mask，按该plane的`Common.color`在白底上合成，所有plane后只做一次PC53归一化；该缓存要求owner `Common.depth`为32、100%/mode1、同DPI与canonical vertex-line plane，owner64显示终端仍缺。原生图像输出与CEL预览走独立的request路径。详见[Stored Vector Owner Rendering Contract](vector-owner-rendering-contract.md)。

持久矢量编辑主要以headless core与production CLI提供，作用于同DPI 32/64 owner与原生16倍plane；每次操作在私有候选上完成，成功后发布一条Undo/Redo，或按原生规则只发布存储变化。有限的现有UI入口是eligible传播family的plane-properties颜色控件，以及`EDIT_JOINTLINE`/`EDIT_LINEWIDTH`菜单的矢量子集：无选区或矩形选区可达；Mask/VectorIndicated选区的coverage适配要求`plane.raster`，在矢量目标上拒绝；JINT菜单对`performed=false`、`storage_changed=true`的合法Paint Region候选按converter damage发布一条history。这些菜单不构成完整原版UI验收：

- LineWidth：Line、Vert-Line、Temp与Paint/Select owner的五种模式，支持整帧、owner像素矩形/mask的逐节点插入与原生菜单路由，并重建共享/保留端点描述符与缓存；见[Vector Line Width Contract](line-width-contract.md)。
- JointLine的Gather、普通Join（含宽度平台）与菜单参考上下文，轮廓Smooth kernel、local 9009命令及`Tool/LineSmoothTool/pref.pff`，以及9010/9011节点侧标志；Paint `0x21200000` 与 Select `0x20800000` owner另有Region JointLine：按有序Border Region快照调用`5B22C0`（extra=1），普通connector MC flags为`0x41`，direct/execute/菜单与新`JointLineSession`均可用；目标切分可在`performed=false`时改变存储并记录history，Document adapter和MainWindow的`EDIT_JOINTLINE`菜单均发布这一情形，正converter damage记录一条history。221/244 pure211内部peer命中在原版进入失败的VertLine下转与无检查访问，现代保留原子拒绝，属于原版安全边界；Select208共享有效Region后端，四条headless路径和真实CLI均按32/64位验证。见[Vector Line Edit Contract](vector-line-edit-contract.md)。
- LCOL：WholeVector1整对象改色，WholeVector0切分Line run与Partial Face（矩形或采样mask、多轮廓与边界交叉）；LCOL所有公共候选（含no-op）现经target-owner持久normal RGBA/AA2 consumer准入，沿累计预算检查全部hidden sibling、Face闭合/材质与固定点域，失败保留完整CEL/H、选区generation和旧Redo；此为现代输出保护，不改变原版saved-damage历史门。见[Vector Line Color Contract](vector-line-color-contract.md)。
- 菜单Fill/ChangeGray与Clear（`vector-fill`、`vector-change-gray`、`vector-clear`）：Fill按原query精确接受`0x22100001`，第二Paint别名（包括mode4）属于原版默认query排除边界；Fill owner可为mode1/4；仅该child plane为opacity mode4时写入WORD luma不透明灰并保留已保存的mode4，渲染器按存储颜色绘制既有Face/Line而不重新投影；owner4在普通RGBA/image中继续低层，在Main Preview绘制该owner后截断，reference helper仍完整遍历；ChangeGray接受两个Paint别名并拒绝opacity mode4；非空间路由处理marked或全部目标Face，app bit0加非零选区走原生`616950`选区复制（whole0先给私有Paint0 Face改色再映射复制，whole1以空PlaneMap复制几何并只改每个Region已有的第一个目标Face）；Face写入经首backlink detach、末次引用深释放，flags `(old&0xFFFFFFF1)|1`，仅ChangeGray对alpha低于FFFF的原solid保留旧alpha；正raw context即记history（同色写入可无存储变化而有history），空context但存储变化时无history发布。ChangeGray另有Line路由：在Line `0x22100000`/Vert-Line `0x24400000` owner的Vert-Line子plane及Paint/Select owner的pure Line子plane上改写LC的Color64（alpha强制`0xFFFF`、保留RGB48，不做luma）；marked路由先按MC mark `0x10000`把每条含mark的Line拆为连续mark run（原生`5EE950`第三参数为0才执行该prepass，非零即跳过，对应app bit `0x20`；bit0置位或plane无`flags[3]`时改写全部Line并跳过），空间路由不经`616950`，直接用实际state1/2矩形或state3/4 mask切分原Line并改色所选run；正raw context即使未选中任何Line也记history。Fill/Gray空间粗测为四条严格整数边比较：owner内部的零宽/零高逻辑框可通过，mask路由按`5C76E0`忽略SDK `IntersectRect`的失败BOOL，相离、仅接触或退化的逻辑框保留实际mask extent，故可编辑并记history；落在owner边上的零框仍为粗测未命中。Clear的Face路由（app `0x200`置位、`0x100`清零）有marked、FullPlane与空间三条：bit0清零时owner须带scope marker，按Face mark选Region；FullPlane先给选中plane的全部Face置mark并持久化该plane的`flags[3]=1`（空plane亦然），再走marked路由；bit0置位且选区state2/3/4时经一次`616950`选区复制（空PlaneMap、非空返回Region收集器）取得Region，state4需显式传入真实208缓存包，严格整数粗测未命中时不做快照也不写history。随后删除选中plane（选中数等于全部Paint子plane数时为全部）的Face，总是materialize同一组Region ID，粗测通过后总是记一条history（含NULL包、空缓存与无选中plane）；Clear保持Document选区不变，不执行原生`Doc+284`全局scope mark刷新，也不把state2/3提升为4。Select208另有显式runtime启用的Pure-Line FullPlane1 Clear：按child visible/marked与bit0/child scope筛选，忽略busy和高flags，退休含空成员的全部LC，只清MC.line并保留Border/材质/marks；无Paint prelude/materializer与本次Clear history，保留可执行旧Redo；非Full marked Whole也已补齐：bit0/0x10清零、ANY MC mark退休整LC，空/无mark LC保留；实际2/3/4 scope仍捕获但不限制Whole命中，accepted两侧Loop核验（secondary parent可NULL）后跳过materializer，dirty为旧LC框，无history并保留旧Redo。Point ANY/ALL也已补齐：bit0与实际state2/3/4、low4仅切换前置谓词，Point优先low0x10；按真实16x选区切分并detach命中span，保留分段几何/侧Loop/材质，NULL parent合法、空LC保留；dirty为旧命中LC框且无Clear history，旧Redo可执行。marked Trim亦补齐：bit0清零、low0x10置位、low4无效，保留段按原生LC顺序创建并重建incoming端点；context含新LC缓存、damage仍取旧LC框，NULL parent安全且无materializer/history，完整CEL/H/RGBA/旧Redo与实际CLI已覆盖。active Paint双alias触发Pure兄弟Clear亦已补齐；only-Paint在有效请求下完整no-op，Paint Faces/材质/H/旧Redo保持；Select Face/combined经exact owner gate与Paint RTTI静态证实为原版排除边界，已从待实现项移除。原默认query registry仍不含208。Clear另有Pure-Line路由（app `0x100`置位、`0x200`清零；`0x4`与`0x10`及FullPlane均已接入）：按物理顺序选中visible、marked且busy lane不等于1的子plane（跳过其中Paint子plane，active为Paint时仍可编辑合格的pure-Line兄弟plane，不检查子plane scope marker）。FullPlane（state1）对所有标志组合优先：先按原始Border Region顺序把任一Face带mark（`5A1B40`，含隐藏Face）的Region加入pending，再给选中pure-Line子plane的全部MC置`0x10000`并持久化子plane `flags[3]=1`（空子plane亦然，Paint Face不置mark），之后软释放每条非空LC（`5DBAD0`→`5DA7E0`→`5D85B0`）；同一LC重复引用同一MC可接受，竞争的跨plane LC所有权拒绝。bit0清零时，`0x100`/`0x104`任一MC mark即软释放整条LC（`5459F0` option0，忽略`0x4`），`0x110`/`0x114`为marked Trim：标记MC离开LC，每段连续未标记run成为新LC（起始未标记prefix追加，每次marked→unmarked生成的段插入源LC之前），在标记转换处按incoming MC重建端点后退役源LC。bit0置位时Point优先于`0x10`：`0x101`/`0x111`任一命中即进入，`0x105`/`0x115`先经`5C7F00`/`5C7E70`的ALL谓词（已存LC/MC框按原值参与四边测试，不预先修复），再用实际矩形或mask（失败裁剪保留mask extent，不经`616950`/208转换）detach所选span；inside状态在LC逻辑首端点采样一次并跨MC延续，方向相关的无变化终端事件翻转下一MC的状态（`5D7E90`）。所有plane的原pending Region合并后只materialize一次（`5C1E10`），pending Region须位于同一原生Region pool page；粗测通过后总记一条history（含无mark、无可用plane、mask未命中、无存储变化及仅marker或仅materializer变化）；`erased_lines`统计已退役的原LC身份，部分切分可在`performed`为true时为0。显式Paint选区包在Pure-Line与Vert-Line路由上于粗测之前即拒绝。FullPlane中Loop重复同一MC侧对的源可通过leaf，但实际Document consumer拒绝其输出，公开路由不发布。Clear另有Vert-Line路由：作用于Line `0x22100000`/Vert-Line `0x24400000`/Temp `0x20000200` owner的Vert-Line子plane（`0x21210001`/`0x21220001`），owner须可见、marked，并由调用方启用runtime门（原版默认query registry不登记这三类owner，因此不声明默认菜单query一致）；`0x100`/`0x200`不参与选路，显式Paint选区包在粗测前即拒绝。按物理顺序选中visible且marked的子plane，bit0清零时还需该子plane自身的`flags[3]`，busy不读。FullPlane（state1）按原生`646640`依次释放物理MC、剩余自有Vertex（含孤立Vertex）与物理LC，保留`current_plane`、全部Common字段与其他子plane，空子plane也报告performed；`context_dirty`为已存正面积LC框之并（现代damage，不复现原生history记录中的NULL矩形字段）。bit0清零时任一MC带mark即整条释放该LC（Whole）；bit0置位时以实际矩形或mask（失败裁剪保留mask extent，不经`616950`/208转换）走Point，保留命中Line的范围外run（`0x4`要求整条在内），Point优先于`0x10`，marked配对Trim现按实际scope与可见Vert peers重放（精确Float32 key仲裁，先复制保留run再退役原LC）。Paint owner上app `0x300`为有序组合Face+Pure Clear：同一Editor/Integrator依次执行原生转换、Face删除、Pure删除与一次materializer，低位4/0x10不切换组合空间Region worker。实际scope与bit0无关地绑定；仅当有选中子plane且为FullPlane或实际scope为正时记history，与BOOL及存储变化无关，state0 marked删除只发布存储、不记history并保留旧Redo。`vector-clear`接受`--selection`/`--selection-all`，空间Face路由需`--vector-app-flags 513`，Pure-Line路由用256/260（marked）、272/276（marked Trim）、257/273（Point）、261/277（ALL Point）及`--selection-all`（FullPlane），并输出`erased_lines`。Clear直接路由与会话在冻结Document之前读取选区mask的`mutation_generation()`，保持先冻结Document、后复制mask的顺序，每次currency检查都要求同一mask对象与同一generation。两种会话冻结完整当前`DocumentData`（含无关层、preview、H、保留original、嵌套original与raster backing）及不可变mask bit与已分配空块。Fill/ChangeGray会话与Clear会话一样经四参数stop-aware `Document::transact`发布，Undo槽分配期间的停止请求会恢复内容并保留旧Redo。`VectorFillMenuRequest`/`Result`/`Session`为24/96/800字节（Session因不可变选区witness由744增至800），`VectorClearMenuOptions`/`Result`/`Session`为8/96/8字节（Result因`erased_lines`由88增至96，macOS arm64），C++调用方需重编；Clear另有`FrozenVectorToolSelection`重载与两个会话构造函数；CEL/PFF不变；见[Vector Paint Menu Contract](vector-paint-menu-contract.md)。
- BFIL Paint目标：原始span Region查询、LightColor、矢量LightLine源复制、正gap修复与负有效gap的seed重查/Face写入/pending materialization（signed像素/毫米、普通Bucket及实际CLI/BatchSet）、Include1混合成员run切分与公共边界溶解；见[Consecutive Fill Core Contract](consecutive-fill-contract.md)。
- Eraser：Point/Whole/Trim release packet，以及原生1x Square/Circle手势producer与`vector-erase-stroke` CLI；全局最小宽度偏好只作用于1x Circle。子plane全为Paint的Paint `0x21200000` owner上，Paint子plane的Whole与Trim手势走grouped Region路由（两者执行同一Region worker，`mode_bits`分别为`0x222`与`0x212`）：真实4x mask（不缩放几何、不超采样；Square在pressure后把mask半径下限钳为2，间距仍用原宽度；Circle强制raw F32 `0x4119999a`即9.6，与全局最小宽度无关），按Border Region顺序删除mask命中Region中当前Paint子plane的Face，ALL计数含隐藏Paint子plane，并总是materialize原Region ID；history以正raw context为准而非删除BOOL，空context但存储变化时无history发布并保留Redo；矩形packet与Point在此类目标上拒绝；`VectorEraserResult`新增`erased_faces`，112→120字节（macOS arm64），C++调用方需重编；Select208的Whole/Trim Paint-child目标另保留原版真实1x mask与raw16 Region查询；Square不强制半径，Circle消费全局最小宽度偏好；选区只清理实际载体与工作框的映射交集，并优化空块；分组保护与history按Region语义保留，双Paint别名32/64与真实CLI已覆盖。见[Vector Eraser Contract](vector-eraser-contract.md)。
- Brush（`vector-brush-stroke`）：Paint/Select owner的Paint子plane上，一次release把客户端样本重放到独立Temp owner，以int32 interval（默认15，`--interval`）渲染hard Square/Circle真实4x pattern mask，trace为私有Work Paint图，再复制进目标plane生成新Face，并精确保存请求的Color64（含alpha0）；选区state2/3/4用实际1x backing清理mask，state0/1跳过；正raw converter context即记一条history（RGBA不变亦然）。正interval的间距为原F32直径乘binary64 `interval*0.01`，非正值间距为0，先于mask半径下限2计算。完整int32 interval是headless共享style扩展，普通Brush构造固定15且七字段偏好/对话框/命令不暴露Interval；非正interval按原生叶规则取零间距，正值按binary64百分比计算，无1000钳制。raw Pattern完整保留32位，仅1为Circle、其他Square；普通Brush的AA0/hardness100为独立固定字段；size pressure可选（`--pressure-on`，默认关）：按原生BRSH包规则把Float32样本压力写入Temp宽度节点（仅参数严格大于尾节点时追加新节点），dab尺寸与间距随之变化；Sampling可选（`--sampling`，默认关；`--sampling-level` 1..20，默认4）：16槽环最多保留15项，固定取最新5项，原始坐标有符号求和后向零截断取平均，压力按binary64自新至旧累加后存Float32，pending由1增为2，release的四次Move与第五次平均给出终点；Temp accuracy为`f32(level*level)`，最大垂距为`f32(64+8*accuracy)`，zoom低于4096时按`4096/zoom`放大；profile要求opacity pressure/fade关闭、hardness100、有限正owner DPI、native16子级和实际32/64 carrier，MaskMode0/1现冻结Down时ClickColor64并条件合并材质；release在准入前持有实际选区mask及其`mutation_generation()`，先冻结Document后复制mask，任一generation变化（含ABA）即判stale。`BinaryMask`因每对象generation由64增至72字节（macOS arm64，对齐8），按值嵌入mask的`FrozenVectorEraserStroke`为120字节，所有使用`include/retas/fill.hpp`的C++调用方需重编，当前`ShapeToolSession`/`Document`为1016/1232字节，CEL/PFF不变；该headless命令不增加可选工具；见[Vector Brush Contract](vector-brush-contract.md)。
- GRAD Paint/Select目标：Paint `0x21200000` 与 Select `0x20800000` owner的Paint子plane上新建一个Gradation与独占GradNodes并替换目标Face材质；app flags bit0（默认1）走单次选区复制的空间选择，清零时按plane标记选择全部非空outer Region或marked Face；矢量Add休眠；whole/marked零目标仍分配并释放orphan，保留GradNode high-water，为仅存储变化且不写history；`GradationToolResult` 72→88、`GradationToolSession` 760→792字节（macOS arm64），C++调用方需重编；Select208沿真实Paint child owner/Border/material池复用同一后端；owner/child marked不参与query，flags[3]仍控制Face-mark选择；双别名32/64完整CEL/RGBA及真实CLI覆盖。见[GRAD Core Contract](gradation-contract.md#vector-paint-targets)。Shape40002000/combined40000002的GRAD子项已补齐：非零child scope下marked Shape正序、逐occurrence独立新材质、首Face、新先旧后与稀疏H、共享旧材质释放、无空间converter/materializer；scope1零命中以安全快照记录history并截旧Redo，scope0无history。edited first-Face/旧材料限current combined owner，完整material reciprocal为现代安全边界；direct/Session/真实CLI、32/64完整CEL/RGBA/PNG及UndoRedo覆盖，未运行原版或设备。详[Shape GRAD合同](gradation-contract.md#vector-shape-targets)。
- ChangeGray的Temp20000200子项已补齐：双Vert-Line别名、32/64、marked分段/skip/force/equal、真实state1–4 rectangle/mask、BOOLfalse的正context history、完整CEL/H/RGBA/UndoRedo、原子失败/实际CLI；复用六池和stored-Line consumer；Fill继续独立拒绝，mixed-Line扩展见下项。见[Vector Paint Menu Contract](vector-paint-menu-contract.md#38-changegray-on-line-planes)。
- ChangeGray的Paint/Select current Vert-Line子项已补齐：原版CEL加载/global factory与真实owner history可达；双owner/双Vert别名、32/64、marked/force/skip/equal、state1–4实际选区与BOOLfalse正context历史、完整CEL/H/RGBA/UndoRedo及实际CLI覆盖；Vert自有V/MC链与Border独占，不走Paint converter/materializer。普通六池Line/Vert/Temp的active Pure在空间/正context history中误用parent+3E8，保留原子拒绝并记为原版布局安全边界；Temp active Vert的Pure兄弟另已补齐，普通Line/Vert在history强制重绘中对Pure强转Vert后空指针解引用，后者亦属原版安全边界。见[Vector Paint Menu Contract](vector-paint-menu-contract.md#38-changegray-on-line-planes)。
- ChangeGray的Temp mixed-Line子项已补齐：当前双Vert别名、双Pure兄弟别名、隐藏/可见、32/64、marked/force/skip、state1–4实际选区、BOOLfalse正context history、共享端点与非current Vert承载Pure拓扑、稀疏H/完整CEL/RGBA/UndoRedo及实际CLI；沿用全图所有权和consumer准入。active Pure与普通Line/Vert含Pure兄弟保留静态已证安全拒绝，不计缺失实现。见[Vector Paint Menu Contract](vector-paint-menu-contract.md#38-changegray-on-line-planes)。
- Clear的Temp20000200全Vert子项已补齐：双Vert别名、32/64、FullPlane/marked Whole/Point ANY与ALL/paired Trim、实际state0–4 scope与选区history分离、空Full重复history、visible未marked兄弟的独立opaque绿色像素、完整CEL/H/RGBA/UndoRedo及实际CLI；前置预算、实际mask currency、停止/分配失败和旧Redo回放均覆盖。Temp20000100 prelude、混合/raster兄弟与depth8仍独立记账，不宣称原默认菜单启用。见[Vector Paint Menu Contract](vector-paint-menu-contract.md#47-vert-line-route)。
- Clear的Temp20000200全Pure FullPlane子项已补齐：current与兄弟双Pure别名、32/64、按child visible/marked及bit0/scope筛选、busy和其余flags不参与；只退休LC并清MC.line，保留几何/marks/尾部及pool0–4的H。空LC、空child、重复成员、稀疏/热H和原生截断damage均覆盖；无Clear history，保留可执行旧Redo。direct/Session/实际CLI比较完整CEL/H及RGBA32/64，并核验失败原子性。有eligible Vert的mixed Full与nonFull mixed/Pure仍独立记账，原默认query仍不启用Temp。见[Vector Paint Menu Contract](vector-paint-menu-contract.md#414-temp-pure-line-fullplane)。
- Clear的Temp20000200 mixed FullPlane中仅Pure参与的子项已补齐：current可为双Pure或双Vert别名，隐藏/未marked/bit0清零且scope0的Vert跳过reset与历史收集；Pure soft release保留Vert列表/几何/LC，并支持Pure几何由该Vert拥有或双方共享端点。全部Vert须按本次flags不eligible，含空Vert也不豁免；保留generic damage、无Clear history与可执行旧Redo，完整CEL/H/RGBA与实际CLI覆盖。见[Vector Paint Menu Contract](vector-paint-menu-contract.md#415-temp-fullplane-with-ineligible-vert-siblings)。
- Shape、Polyline与LINE/CURV写入Paint Face或持久Line图，包括Paint选区填充/轮廓、Shape/Polyline在Vert-Line与pure-Line子plane上的选区输出，以及LINE/CURV选区；active Face内的选区Line输出按有界线性树/open-spine内部hole证书准入；Polyline Paint轮廓可用`PolylinePaintMaskOptions`/`--minimum-width-on`捕获全局最小宽度（4x mask阈值raw 2.4，非9.6）；Line选区state4为真实bitmap backing，与Paint cached 208 indication不同；`ShapeToolSession`/`PolylineToolSession`布局变化，C++调用方需重编，CEL/PFF格式不变；`ShapeToolSession`冻结完整当前`DocumentData`与不可变选区副本（mask bit与已分配空块），光栅源按不同底层存储去重复制和比较，矢量目标逐坐标累计并检查储存量，源在准备或回滚期间变化时保留较新live数据与旧Redo，并经停止感知的`Document::transact`四参数重载发布。输出先经实际Document consumer准入；见[Vector Tool Output Contract](vector-tool-output-contract.md)。

矢量 producer 的当前补齐范围包括 grouped Point 的8/50 mask→Region→copy/delete链、Paint/Pure/Vert混合owner的grouped目标、BRSH两Paint别名的owner/child mode1–5与各自浓度0–100（仅child4投影白RGB+luma alpha，保存材料绘制不消费child模式/浓度）、Temp混合FullPlane的选择性Vert历史、非Full中不消费Pure的Vert路径、Vert/Ruler/Shape的空child Copy，以及BFIL从带Vert/raster兄弟的Paint212源复制Border。BRSH非页面carrier已有独立DPI合同；Circle最小宽度按实际base_scale计算。PLLN的全局最小宽度已按consumer分派：Paint轮廓实际使用，raster的H16分支、Line持久几何和fill-only保留原生不变输出；Shape Paint直接内外primitive不消费该floor。各项保留原子失败、CEL重开和原版静态证据边界。

V06 的 BRSH owner 扩展所需图像后端已接入 Paint/Select：普通导出使用 target32/64 的分数4× LC/Face临时面，CEL缩略图使用normal1；owner mode1–5/浓度0–100、mode2的完整present终端、mode4继续下层、mode5保留白色及WORD零alpha RGB分别遵循静态原生分派。BRSH现开放owner mode1–5/浓度0–100；新增profile在发布前把整篇native4验证计入原操作预算，并接Document合成/点查询。density100/mode1或4的原normal2合成及其他producer准入保持独立；不支持的混合stack或页面预算原子拒绝并保留旧Redo。合同见[Native Image Output](native-image-output-contract.md#paint-and-select-temporary-surfaces)。

V06 的 `EDIT_AIRBRUSH` 矢量 producer 已接 core/Document 与现有 `airbrush-effect` CLI：Paint212和可操作fresh Select208按原生scope/实际state2–4选区收集Region，normal1读取实际solid/Gradation/Texture；排序Color64的2–250类均值与>250实际像素分支、Q/W、两轮膨胀、共享Texture和局部typed history分别实现。非solid Face的运行时潜在颜色随材料切换保留，native clone/history与CEL重开清零；Save不清live值。载入Select的runtime-operable门控保持原生拒绝，未新增UI入口。静态合同、资源边界与中文镜像见[Vector Airbrush Effect](vector-airbrush-effect-contract.md)和[中文合同](zh/vector-airbrush-effect-contract.zh.md)。

V06 的 Clear 已接完整有界 headless action 与 `clear` CLI：七深度 raster Rectangle／Mask／AlphaCopy、FullPlane、实际 DPI 和物理 cursor、混合 Paint／Select／Vert、逐 owner helper baseline、空 RasterPlane item、一个 compound history 与末尾全局指示刷新。Clear pending Region 跨页采用明确的重建 page-ID／slot 顺序，保留去重及 related 抑制；不宣称恢复 CEL 未保存的 heap 地址顺序。独立 Vert 的 partial Paint history 使用完整 child 拓扑安全范围，其他空间 pointer-order 门禁仍独立。合同与镜像见[Clear Menu](clear-menu-contract.md)和[中文合同](zh/clear-menu-contract.zh.md)。

V06 的 canonical 有效保存规范化覆盖 Line／Vert／Temp、Paint／Select、Ruler、Shape：文档加载一次性重建实际 pool H、width 首末参数与 Common.position Length；writer 私有副本按原生 mask、nullable／tagged pointer 和 packed-ID 顺序写出，保留 live flags、潜在 Color64、实际释放后 H、Texture 图像原字节与独立 raw codec。ExactRaw 保留原字节旁路，并按实际写出的 H 判断内容变化。接口、load／live 区分、运输边界及中文镜像见[Canonical合同](vector-canonical-save-contract.md)和[中文合同](zh/vector-canonical-save-contract.zh.md)。

V06 的 Shape GRAD 支持当前 combined child 与普通 Pure Line／Vert-Line／Paint 兄弟共存，覆盖六个 family 别名；兄弟归属链参与预算和独占性检查，非首 Face、兄弟字节与 suffix 保留。普通兄弟不独立绘制，Shape 借用的 Line 仍参与输出。`gradation --shape-mark-all` 在当前 combined child 显式建立运行时 Shape 标记和 scope，使规范保存后清掉瞬态位的 CEL 可经 headless CLI 编辑。历史捕获整个目标 owner 内容，并由完整文档快照检测过期编辑；原版 `4513A0` 对普通兄弟存在未检查的 Shape 强转，此项明确属于重建安全扩展。跨 plane 的首 Face／旧材质释放仍受 current-owned 限制，见[GRAD合同](gradation-contract.md#vector-shape-targets)。

W16 偏好工作流覆盖 PrefInfo、纸张、压感、工具、浏览器胶片、窗口布局预设、镜头进度和指示、批处理集合及摄影表。浮动变换、阴影指定与八倍色线的临时像素预览均有实际入口。Windows Shell 与可移植 DBCS 排序共用目录优先级；机器和 NLS 版本差异保留独立验收。SVD 的五项导入设置经 WCEL 读取器影响栅格尺寸、画框、指示图层及边缘覆盖率。面效果与通用拓扑兼容仍归 GAP-F04，平台和设备验收归 P02/P03。见[应用偏好合同](application-preferences-contract.md)及[中文镜像](zh/application-preferences-contract.zh.md)。

共享Region集成、交点、源复制、gap、detach与mask转换kernel见[Vector Topology Kernels Contract](vector-topology-contract.md)。仍缺：交互式矢量手势与UI入口（现有plane-properties与JINT/LVOL菜单子集之外；菜单的mask/state4选区适配见GAP-V01）；跨原生pool page的指针序（CEL不存heap地址）；工具、copy和image的逐caller DPI、一般affine copy与实际carrier合同见[坐标合同](vector-coordinate-topology-contract.md)，编辑保留native16子级及原有family/scalar安全域；无法从CEL恢复的旧Temp graph/事件历史；BRSH指针/UI入口。跨plane Face／材质归属的 Shape GRAD、Temp20000100和会消费无效Border的非Full Temp Pure保留明确恢复/安全边界。证据为PaintMan 6.6.0静态ASM与macOS功能测试，不含原版runtime、Windows/FreeBSD或完整UI验证；工具入口仍为29/34。

标准图像导出、`paintman_process render`与CEL保存缩略图会先尝试原生文档输出路径，对应PaintMan的request 322（导出）与61（普通预览），361质量预览策略可运行但未接偏好。适用文档可含普通Line/Vert-Line/Temp owner、General raster owner（`0x10000100`/`0x10000001`）、合同内Adjust及已准备的普通Text/Indication owner；所有请求排除selection，导出另排除shadow。General plane按原生逐深度leaf进入根终端：32/64 RGBA按owner density转换，64位目标的child fixed alpha与density按位OR，无表时mode5白键按转换后RGB判定；有表时copy绕过白键，非copy在映射前判原始精确白色；owner mode2同DPI plane强制100%并对缺失块填白、存在样本写数值255 alpha（64位为WORD `0x00FF`）；1/8位为覆盖mask，RGB24以下一物理字节作覆盖并拒绝越过tile的lookahead；无原生leaf的深度组合跳过存在样本但仍计入fast-copy判定；2x/4x/8x高DPI一位plane使用cell计数leaf，8x到64位目标另有WORD leaf（signed32回绕与双倍行步长，越界行拒绝）。Line owner以plain 1x或fractional 4x采样后进入根终端；普通Text/Indication以独立glyph→leader、owner浓度和32/64 alpha进入同一目标，保留saved-child计数及根finish。其他family或元数据整篇回退legacy composite；静态Text部分浓度要求native整篇准入，域外混合graph明确拒绝，不回退legacy。原生request输出32位，64位为显式扩展；Adjust表在完整owner栈绑定，General逐plane消费，Line在临时面resolve后消费；空白Line tile的copy也保留映射后的透明RGB。General child的其他DPI比例按原生default跳过，并保留原始child数量对fast-copy的影响。非恒等根图像缩放、其余owner mixed-DPI和原版runtime像素golden仍缺；Gaussian Adjust已附着状态按[Adjust合同](adjust-render-contract.md)实现，归档危险路径保持拒绝。详见[Native Image Output Contract](native-image-output-contract.md)。

`ScoreDocument::copy_cel_numbers()` 和 `paintman_process score-copy` 从 primary exposure rows 派生编号到启用的 derived rows。它复用重复 primary anchor 的派生编号，按 native marker 的上/下步进和 prefix-bump 规则处理旧标签，不改 primary cells；CLI 命令不接受额外参数，SXF 文本选项仍仅接受 ASCII。操作通过一次 cell-only history 发布并置 dirty，即使结果字节相同也会生成历史，清除 redo；Undo/Redo 只替换 derived cells，保留其他实时 Score 字段。API 在候选副本上执行，取消、回调重入、异常或工作量计数溢出时不发布部分内容。

`encode_score_csv()` 与 `paintman_process score-csv input.sxf output.csv` 提供独立的 headless CSV 输出：两组 exposure rows 与 Voice 按逐帧 byte contract 导出，默认资源使用 PaintMan 自带中文编码字节，无 BOM，不修改 SXF、Score path、dirty 或 history。它保留 native marker优先级和只对 Voice doubled-quote 的字段规则；消费到的 layer name CR 拒绝，避免猜测 ACP/DBCS 换行映射。该命令不是 native Save As/UI生命周期，完整字段、预算与source边界见[Score CSV Export Contract](score-csv-contract.md)。

`ScoreDocument::create(ScoreGeneral, bool)` 与 headless `score-new` 从输入 SXF 的 General 元数据模板创建一份新 Score。CLI 的 `--frames`、`--layers` 可覆盖模板尺寸，`--add-bg 0|1` 决定是否把 `-BG` 放入总图层数中的首槽；省略尺寸选项时使用输入模板尺寸，不代表原版内建 New 默认值，native builtin New defaults to 48 frames。创建要求帧数 4–6000、总图层数 1–100、正 FPS、六个显式 settings、七个 visibility 槽及空 General suffix；重建写入前五个 native settings `1,4,8,2,16` 和 visibility `1,1,1,0,1,1,1`，保留调用者提供的第六个 setting。原生全新构造时第六值尚未证实。创建重置 frame/layer cursor 为 0，生成 primary/derived 成对 canonical 名称及 stride-10 空 exposure cells，voice 为每帧 6 字节、objects 为 8 个零字节，direction 与音频引用为空；不继承输入 exposures、objects、音频或其他 archive suffix。Scene/Cut 的完整 raw 8 字节（包括末尾四字节）及 FPS、显示、辅助线和 page 元数据从 General 模板保留。新 Document 初始路径为空、history clean。

`set_general(ScoreGeneral)` 与 `score-general` 支持同尺寸元数据更新，以及受限的现有 Score frame/layer 尺寸变更。CLI 的 `--fps`、`--scene-number`、`--cut-number`、`--frame-display`、`--guide-line` 与 `--page` 对应六个元数据字段；Scene/Cut 更新只替换大端序前四字节并保留后四个原始字节。同尺寸更新接受有效 cursor 并只为六字段记录选择性 history；即使六字段完全相同，仍新增一项 dirty history。尺寸变更忽略请求 cursor，保留 live cursor 并在缩小时夹到有效上界。settings、visibility 与 General suffix 不能由此命令修改。尺寸变更要求 FF07 能通过 typed semantic projection；不支持语义的 raw payload 仍可读写、插层和执行同尺寸元数据更新，但尺寸变更会在投影失败时拒绝。执行顺序为旧 F 处增删成对图层、调整帧尾、最后应用六字段元数据，再仅清理 SECOND Pencil collection；Undo 按逆序恢复 pencil、元数据、帧与图层。增长的 paired layer 使用 field 1、stride 10 和空 cell，名称取首个未使用的 PRIMARY ASCII 标签 A..CV，比较不区分 ASCII 大小写并在 NUL 处停止；宽 locale 名称匹配尚未核实。Pencil 清理会按新尺寸裁剪或拆分 SECOND collection 中的点列，拆出的尾段追加到该 collection，Motion collection 原样保留。空点列不变；发生越界时，1/2 点记录整项移除，长点列按首/尾裁剪或分段处理，尾段不足两点时丢弃；首次 Undo 捕获完整后态，之后 Redo 使用固定快照。结构变更在发布前核对撤销快照与 FF07 对象的存储量。溢出时不发布数据、历史或缓存。`FILE_NEW_SCORE` 已接生产文件 UI；`SCORE_SET_GENERAL` 的尺寸编辑仍只有 core/CLI 能力。音频播放UI仍缺；CutFolder创建SXF/路径关联与Score MotionCheck已接headless工作流，见[Score工作流合同](score-workflow-contract.md)。`score-tsf` 已提供有界的 TSF 5600 headless scaffold：从 Derived exposures 和指定 General 字段生成独立 `.tsf`，不等同原生 CutFolder sidecar 生命周期或完整 Score 转换。格式与边界见[TSF 5600 Contract](tsf-contract.md)。`score-new` 从输入 General 模板创建并可显式覆盖 frame/layer 数量；现有 Score 的尺寸变更由 `score-general --frames N --layers N` 提供。Score 文件/New/曝光 UI 与默认值见[文件工作流合同](file-workflow-contract.md)；其余结构编辑按独立缺口记录。

`ScoreDocument::bind_sound()` / `remove_sound()` 提供 headless 声音文件生命周期。绑定要求已有 Score path，可把 WAV/classic AIFF 拷贝到 Score 目录，或显式保留外部引用；OPEN 对 FF06 路径与 metadata 采取 best-effort解析，失败时保留opaque wire reference。跨目录 Save 更新FF06相对路径但不移动音频；声音变化置dirty、不入Undo，且不会被既有history快照回滚。`sample_score_sound()`按600Hz tick读取一帧的有界波形投影，不提供播放。文件类型、metadata/sample算法、引用路径和删除所有权见[Score Sound Contract](score-sound-contract.md)。typed FF06路径支持显式ACP选择和DBCS完整字符转换；小数waveform先量化unsigned16.16，再按原版顺序截byte rate，AIFF可显式传入native Fixed。详见[声音播放合同](score-sound-playback-contract.md)。Windows跨目录owned copy、同名/异名替换与身份校验删除已实现，使用64位卷序列号与完整128位文件ID；新目标以同目录hard link独占发布，删除在核验后的句柄上执行。Windows 文件生命周期见[Score Sound Contract](score-sound-contract.md#windows-behavior-checks)。W15已接共享PCM播放、41042/41043 core/CLI、MotionCheck sink及可选Qt设备adapter；声音UI、QuickTime舍入和设备执行验收独立保留；CutFolder创建/Score关联和播放声音请求见[Score工作流合同](score-workflow-contract.md)。

`ScoreDocument::insert_layer(index, name)` / `delete_layer(index)` 与 `score-layer-insert` / `score-layer-delete` 仅改 primary/derived 两个 row bank、layer_count，以及删除时必要的 current_layer clamp；General 其余字段与其他 section 不变。插入 index 为 `-1`（末尾）或 `0..N` 的 gap；新建 pair 使用 field 1、stride 10 和 F 个空 cell，current frame/layer 数值不随插入移动。删除按 index 移除整个 pair；若 current_layer 大于等于删除后的 row 数，则 clamp 到 `newCount - 1`；删除较早 row 且 cursor 仍在范围内时，不追踪被删对象。唯一 row 不能删除、100 rows 不能插入时 core 返回 false，不生成 history。`LayerChange` 历史只记录 attach/detach、index 和实际 detach 的 pair，因此 Undo/Redo 保留当时的 cursor、General、direction、settings、visibility、raw bank tails 与其他实时字段；例如删除最后一层令 cursor 2 clamp 到 1，随后 Undo 仍保持 1。严格 CLI 只接受 `--index -1|0..N --name ASCII` 或 `--layer index`，重复/缺失/非法参数在写出前拒绝；错误不会发布部分输出。Core `Bytes` 名称保留原生字节，CLI 输入限定 ASCII（空字符串也可显式传入）。已有行及其 stride/cell suffix 和七段 SXF 原始内容都由重建器保留；这是本项目的 transport-retention policy，原生 reader 会跳过 stride 扩展，而原生 writer 仍写 10-byte cells，不把保留策略误称为原版写出行为。插入/删除不触发 CutFolder asset materialization 或 AddBG side effects。示例：`paintman_process in.sxf out.sxf score-layer-insert --index 0 --name X`，再用 `paintman_process out.sxf next.sxf score-layer-delete --layer 0`。

`ScoreDocument::insert_frames(index,count)` / `delete_frames(index,count)` 及 `score-frame-insert` / `score-frame-delete` 对现有 SXF 插入或删除两组 cell banks 和 voice。core 要求正 count；`-1` 表示插入到末尾或删除最后一段。插入实际数量为 `min(count, 6000 - F)`；删除为 `min(count, F - 4, F - index)`（`index=-1` 时按末尾切片）。边界 gate 返回 false 且不留 history。严格 CLI 接受 `--index`、`--count`，并可在两项操作上显式传入 `--adjust-motion 0|1`；缺省为 0。帧插入保留 raw FF07，不要求语义投影；普通帧删除要求 FF07 typed projection，并只调整 FIRST Motion anchors（两端越界时删除，仅一端越界时夹到末帧），SECOND Pencil 原样保留。Opaque、NUL Text 或 tag 不匹配的对象可在普通读写和未调整插入中保留，但 typed deletion 或启用 Motion 调整时会拒绝无法投影的 payload。将带非空 sound binding 的文档另存到其他目录会由 save guard 拒绝；同目录保存保留该 section。

带第三个 `adjust_motion=true` 参数的 overload 为插入/删除提供 opt-in FIRST Motion anchor 调整；既有两参数符号仍调用未调整路径，默认行为与既有调用兼容。调整只作用于 FIRST Motion，不改 SECOND Pencil、Sound 或其他对象。启用时 `count` 还必须能表示为正 int32；插入 anchor 运算使用原始请求 count，即使帧表在 6000 上限处只插入较少帧也如此，并以 32-bit wrap 后的有符号值和 native 非负夹取规则更新区间端点。删除以 `min(raw count, old frame count - 4)` 计算 Motion 区间长度；indexed adapter 的起点是 `min(resolved index, new frame count - 1)`，`index=-1` 从末尾切片解析。它保留 live current-frame cursor；只有输入 cursor 恰好等于 resolved index 时，起点才与原生公共删除路径的 post-clamp cursor 一致。分支还会按原行为更新/交换点坐标。操作用一个 compound history：Undo 先逆序恢复 Motion，再恢复帧切片；Redo 使用固定后态。Motion 历史保留完整对象快照，存储溢出或语义投影失败时整个操作不发布。示例：`paintman_process in.sxf out.sxf score-frame-insert --index 2 --count 3 --adjust-motion 1`；不传该选项或传 `0` 保持旧帧编辑语义。

插入在所有 primary/derived rows 和 voice 中加入零记录，保留 frame/layer cursor；删除同步移除所选切片，只在 current_frame 超出新范围时夹到 `newCount-1`，不会因删除位于 cursor 前方而移动 cursor。Undo 删除固定 inserted range，Redo 重新建立零帧；Delete Undo 恢复首次捕获的 cells/voice 原始切片，后续 Redo 不刷新快照。History 不回滚当前 cursor 或其他 Score 字段。旧 cell/voice stride 扩展在重建 transport 中继续保留，新记录的扩展尾部补零；这属于 rebuild policy，原生 writer 固定发出 10-byte cell 和 6-byte voice。图层/帧独立命令没有 MainWindow UI 路由，公共 41030/41031 仍未接；它们保持各自的行/帧切片语义，不替代 `score-general` 的复合尺寸更新，New/default与文件曝光UI已由GAP-W02接入；其余UI与设备验收分别归W13/W15；CutFolder关联TSF非UI已由F03/N19 fresh package接通。TSF 5600 codec 与 `score-tsf` scaffold 另见[TSF 5600 Contract](tsf-contract.md)。

`ScoreDocument` 将 FF07 typed projection 按需缓存；原始 FF07 payload 在没有语义操作时仍保持原样。`decode_score_objects()` 覆盖 Arrow、Text、FadeIn、FadeOut、Overlap 五种 Motion kind 与 SECOND Pencil collection，提供 `PreserveWire` 和 `NativeCanonical` 两种输出策略。PreserveWire 保留原 coordinate width 和所有 record/suffix bytes；NativeCanonical 按 signed coordinate 与原版比较规则选 16/32-bit point width（负数也满足不大于 65535 的比较）；写 16-bit 时仅序列化低 16 位，不回写或重载 live model。含 NUL Text 或外/内 tag 不匹配等 payload 可由普通 Score 文件读写保留，但 typed semantic projection 会拒绝它们；插层和同尺寸 General 更新不要求此投影。解码器会检查结构化记录的数量、剩余字节与存储量。

`delete_frames()` 在 typed FF07 上仅调整 FIRST Motion anchors：缩短后两端都越界的记录删除，仅一端越界时夹到最后帧；SECOND Pencil 不变。Motion delete/move history child 在 frame child 之后追加，Undo 按反向顺序先还原 Motion 记录，再恢复被删帧；首次 Undo 捕获完整后态，之后 Redo 使用固定快照。`set_general()` 的尺寸变化只清理 SECOND Pencil；原始和 typed 状态先快照，程序核对完整对象及其撤销记录的存储量后再发布结构变更。

SHAP 现有独立 core/CLI contour 操作接受 type 0 rectangle、type 1 ellipse 与 type 2 polygon，type 3 hidden ruler mode 尚无 adapter；CreateLine 与 CreateFill 可分别启用，且至少一项开启。packet 的中心/半径是 owner-local 1/16 像素整数，角度是 -360..360 的有限 float32。`ShapeOutlineContour` 把向量几何与 per-span endpoint profiles 一起交给 renderer；填充由闭合 face graph 单独生成，不创建 outline duplicate 或 join/alias 强制线；旧 `shape_outline_geometry()` 保持 ellipse-only 的兼容 AA2 几何契约（正长度 span 准入与 alias fallback）；生产 thin ellipse 走独立 native mask backend。调用方必须使用 contour API 才不会丢失矩形/多边形角 profile。Polygon 必须显式指定 `--polygon-points`，范围 3..100000；generic `shape` 可从偏好载入该字段，或显式提供 `--shape-type 2 --polygon-points N`。`shape-ellipse`、`shape-rectangle`、`shape-polygon` 强制命令类型，ellipse/rectangle 不接受 polygon count。几何先按 native float32/整数顺序生成，并非理想旋转矩形/正多边形的无误差中心线。例如 source-derived outline builder 在 center=(192,192)、radii=(128,128)、angle=0、N=4 时生成 (192,65)、(320,192)、(192,319)、(65,192)，首尾坐标相同但 endpoint identity 独立；fill graph 则以首顶点 identity 闭合，不添加 outline duplicate。这不同于把理想圆周点直接取整的手算 diamond。该点序来自 source-derived 算术合同，本身不构成原版 runtime pixel golden。Paint/Select、Vert-Line与Paint pure-Line矢量目标的持久Face/Line输出、Paint选区与输出准入见[Vector Tool Output Contract](vector-tool-output-contract.md#3-shape)。

`PolylineToolSession` 与 `paintman_process polyline` 接受已完成 pointer/view lowering 的 owner-local raw 1/16-pixel 整数点。append 只修改暂存点列；连续重复末点不追加。Escape 删除最后一个已存点，剩余不超过一个点时取消；Enter 按捕获的关闭设置提交。Near-start helper 在至少两个点后以128 raw units（8 pixels）为阈值，先忽略 unchanged-last preview probe，再强制该次 runtime 轮廓闭合；probe 不追加，也不改 captured `CloseShape`。Straight path 使用共享 vertex identity 的 Model15 edge，闭合 flag 添加独立的末端首点顶点；坐标首尾相同的 open straight path 仍走 native seam finalizer，但不会多添加一条 edge。

PLLN Curve 使用 signed arithmetic-shift 中点构造固定宽度二次链；angle heading 存储为 float32，PC53/binary64 执行后续几何算术。每段按30° turning gate 递归 half-split（若拆分 chord²<64则用端点 SAR 中点替代）、一次前向 chord²≤16 prune 及 `5A4AF0` control reattachment。之后按 `F32(min(177°, 150° + Hraw/16))` 阈值做单次 ordered partition；保留共享 vertex identity并输出多段 Model2 与 transient kind-0/2 endpoint profiles，不二次 normalize。Profile half均为zero-trim；kind0保留P0/P2但没有control/middle，kind2带quadratic controls和middle；两半均kind0时whole PF为空。闭合两点和完全 prune 的曲线返回空 contour。生成曲线图时检查记录数和累计工作量的表示范围。半线宽为 `float32(dpi * 16 * mm * 0.01968503937007874)` 或 `float32(px * 8)`，保存前不取整。
当前目标仍限普通 same-DPI 32/64-bit raster：Hraw<16使用原 Model flags 驱动的 thin mode1 integer mask direct overwrite，Hraw≥16使用2x AA/Blend。profiled fresh Model2 的 AA admission 根据实际模型、vertex、subcurve、line member、span及profile重建分组界限，不把持久cached rectangle当作依据。原版render-time FPU状态和runtime pixel golden未确认。
`build_vector_path_fill_geometry()` 按source Model `flags & 3` 保留 mode3 straight / mode2 quadratic，并从raw control points生成单个transient face；它不改archive。Fill-only强制runtime closure并使用本session新建的H=0 source graph，忽略inactive pen width/color。原版`55AA30`构造时E4为零，但`55ADD0` FillOnly不读取width，复用既有原版tool可能保留之前E4；stateless core不模拟该跨操作状态。Combined fill使用实际outline宽度。Open或pruned-empty graph不产生finite region，combined时跳过fill而继续outline。该 core/CLI 路径没有 SHAP/PLLN UI route，活动工具入口仍为29/34。矢量目标上的Polyline填充、轮廓与选区走持久topology路径，见[Vector Tool Output Contract](vector-tool-output-contract.md#4-polyline)。当前fill证书仅接bounded simple single loop，不支持holes，也不以even-odd近似替代unresolved geometry。它使用原始端点/控制点凸包和向外舍入的投影误差包络作保守分离证明，没有以曲线细分代替源控制凸包；4 raw gap是现代admission margin，不是native统一epsilon。原生endpoint candidate distance²≤4与graph vertex snap distance²≤16是两项不同门槛。signed scaled16方向面积以64-bit运算累计，quadratic用`4*(A+2*C+E)` scaled midpoint；overflow/zero area拒绝。完整C++参数、selection miss、capture bounds、memory/work caps和error atomicity见[Polyline Core Contract](polyline-contract.md)。

`pref.pff` 当前有受限的 raw record codec、Shape 与 Polyline typed settings owners、shared LINE/CURV provider owner，以及 headless CLI。档案没有外层签名：每条记录由 u16BE label 长度、raw label、非负 i16BE payload 长度（0..32767）和 raw payload 构成；negative i16 与短读拒绝。解码器按记录数、字段长度和可用存储检查输入。Shape 使用原生字段顺序和 bare ASCII key 共 16 项（`ShapeType`、`PolygonPoints`、`CreateLine`、`PenColor`、`PenWidthMm`、`PenWidthPx`、`CreateFill`、`FillColor`、`MagnetOn`、`MagnetPower`、`HVRateLock`、`RateWidth`、`RateHeight`、`StartCenter`、`UseRotate`、`AngleLock`）；Polyline 使用 11 项（`Curve`、`CloseShape`、`CreateLine`、`PenColor`、`PenWidthMm`、`PenWidthPx`、`CreateFill`、`FillColor`、`MagnetOn`、`MagnetPower`、`AngleLock`）。它们分别属于 `Tool/ShapeTool/pref.pff` 和 `Tool/PolylineTool/pref.pff`；LINE/CURV 使用 `Tool/LineTool/pref.pff` 的 12 个 shared keys，字段表见[LINE/CURV Core Contract](line-curve-contract.md)。这些都是 bare ASCII key，不带路径前缀。缺失 key 或第一条同名记录宽度错误时保留当前值，不会跳过错误项查找后续重复 key；整型、Color64 与 double payload 分别按 BE 读写，不归一化布尔值或浮点位型。

`shape-prefs`、`polyline-prefs` 与 `line-prefs` 使用 `input output operation` 形式读写偏好文件；输入 `-` 从当前默认值创建，写入要求 `.pff` 输出并原子替换。CLI 写入完整 owner key 集，保留未被 pending key 覆盖的旧记录；`NativeClose` 与 `PreserveUnshadowed` 两种 merge policy 明确区分旧记录扫描遇到 zero payload 后的行为。现代 key matching 使用 raw byte equality；native Close 在没有 pending 项时会跳过整段 rewrite，这一生命周期行为当前 codec 未模拟。native label 使用 NUL-terminated multibyte scan，而 typed codec 使用 raw-byte lookup。示例：`paintman_process - shape.pff shape-prefs --pen-px 5 --create-line 1`，`paintman_process shape.pff shape-next.pff shape-prefs --pen-mm 0.5`，`paintman_process - line.pff line-prefs --pen-px 5 --in-on 1 --in-length-px 50`，以及在绘画命令加 `--prefs shape.pff --units px`。generic `shape` 通过已载入的 `ShapeType` 或 `--shape-type` 选择类型，显式 `shape-*` 命令强制其类型。偏好编辑命令可同时传 `--pen-px` 与 `--pen-mm` 保存两套宽度；绘画命令则只能选一种宽度，且与 `--units` 冲突的参数会拒绝。Polyline 使用独立文件，例如 `paintman_process - polyline.pff polyline-prefs --curve 1 --pen-px 5`。绘画命令先加载 owner 文件，再应用显式命令行 override，因此参数顺序不影响结果。Line provider 不保存 current Color64；LINE/CURV session start 从活动目标上下文投影并冻结颜色。

`NativePreferenceHost` 提供独立的默认ASCII/显式代码页 RCRegKey 目录 host：read/write Open、打开时句柄/长度与延迟缓存、首匹配/NUL/CR 扫描、ordered pending 与 Close 合并、无 pending 不触及旧文件。Shape、Polyline、Line、LineSmooth、Gradation、Stamp 的 `*-prefs-native` 命令以输入/输出根目录读写各自 `Tool/<owner>/pref.pff`；BFIL 命令要求显式 item subkey，只访问该叶，不管理父级 kind/count。LineSmooth 按原版调用边界先关闭 base5，再关闭 derived3，最终 derived 在前，旧 label 转换两次；每阶段显式错误传播，已成功阶段保留。各 typed native load 共享累计扫描预算。`pff-close-native` 暴露可选 subkey 的无追加关闭；ExactRaw API 和文件式命令保持独立。字符串转换保留原版 CR 覆盖和 NUL suffix 暴露；显式代码页接五DBCS表/1252/UTF8 byte profile、terminal-lead CRT标签比较、严格Unicode子键路径和`--pref-code-page`；LineSmooth两次Close保持同编码。ColorChart A–E已接显式ACP路径桥和RCC/CCF失败回写；Palette/AppColor/Chart七叶及ColorReplace leaf CLI统一编码，保持逐leaf Close、历史与请求失败保护，见[颜色工作流合同](color-workflow-contract.md)。BatchSet已接显式ACP root/list/item/global-provider读写、DBCS尾分隔符保护、Documents/catalog回填、Source0/1/2及Output0/1/2宿主路径、七个native CLI入口和MNG/CF06刷新；编码随callback/owner冻结，原始字节模型与逐叶/逐文件发布保留。CP1252 catalog fallback已按选定RC模块的C-locale闭合：仅ASCII字母折叠、高字节原样/unsigned序，保留role rank及Shell provider优先级，并进入MNG CLI、BatchSet首basename回填和真实编号输出；DBCS/NLS、UTF8动态映射和Shell语义仍独立，见[MNG比较依据](mng-catalog-contract.md#cp1252-comparison-evidence)。其余locale CRT/Shell排序及路径case folding仍独立，DBCS/UTF8非ASCII同rank比较缺provider明确拒绝，见[BatchSet偏好合同](native-batch-set-preferences-contract.md)。其余owner/树级接入及完整locale比较仍开放。见[Native Preference Host Contract](native-preference-host-contract.md)及[中文镜像](zh/native-preference-host-contract.zh.md)。

`load_native_batch_set_preferences` / `save_native_batch_set_preferences` 与 `batch-set-prefs-native`、`batch-set-copy-native`、`batch-set-run-native` 接入全局偏好根下的 BatchSet root/list/item；现支持 Input1、Output2、BFIL23。读取压缩缺失目录、保留跨file/folder字符串继承并应用append后的focus；保存按item、list、root逐叶Close合并目标未知项，不删除stale目录，各查询共享全树预算。输出项必须在保存前解析所有机器字段，environment load/resolve及run-native已接Documents回退、catalog规范化与实际Output关联；catalog文件执行及Divide见[合同](batch-set-catalog-contract.md)，其他item kind和带尾UNC/device root分类仍开放；ExactRaw整树档案接口独立保留。见[Native BatchSet Preferences](native-batch-set-preferences-contract.md)及[中文镜像](zh/native-batch-set-preferences-contract.zh.md)。

`project_shape_tool_material` 与 `project_polyline_tool_material` 从 active `Plane.family`、common `+0x94` opacity mode 和 `+0x4C` depth 投影启用的 Color64。mode 4 使用 `4897*R + 9611*G + 1876*B` 后右移 14 的 grayscale，并设 opaque alpha；其他模式中，仅 family `0x21110001` / `0x21120001` 的启用 line color 强制 opaque alpha，fill color 不做 family 强制。最终对 depth 1 的所有白 RGB 清 alpha，得到 `0x0000FFFFFFFFFFFF`，不依赖输入 alpha；Shape type 3 也会投影 line slot，即使 CreateLine 关闭。仅 normal 32/64 functional raster 路径已验证；其他 family、mode 和 depth 的 source-derived material 变换不表示其目标栅格操作已实现。

矩形和多边形每条直线 edge 使用独立 Model，初始 flags=15；闭合 seam 由不同的 `5B7D70` 内角路径与 `5B4470` 首尾 seam 路径处理，必要时在首/末 Model 上分别 OR `0x10`/`0x20`。transient endpoint profile kinds 0/1/2/3/4 均可由 renderer 消费；kind 1/4 保留 active middle point，kind 3 保留 point0/point2，kind 2 使用 native curved-corner descriptor 并保留显式端点。N=16 轮廓夹具中有 15 个 CP11/30 descriptors；该数量不是所有形状的固定值。descriptor 与 seam 的 float32 trim、active-bounds 由独立 source-derived 表记录；kind 0/1/3/4 行为不变。零长度整数化 edge、退化 seam 方向、整数和溢出、非有限或超出界限的 geometry 也拒绝。这里实现的是 transient outline profile 子集，不是 archive 中已保存的 custom profile codec。

32-bit partial-destination `RCPixelMixerBlend` 使用 source-derived reciprocal multiply 和 inverse-alpha multiply 次序；literal destination `RGBA8(171,171,171,6)` 加 source `RGBA8(2,2,2,2)` 输出 `RGBA8(128,128,128,8)`，core helper 与实际 SHAP write 都覆盖该值。这与 Floating 共用 Blend 语义。36° 的四边轮廓合同还锁定 source heading 先存 float32 后计算 delta，首尾 trim bits 为 `0x3D802963` 与 `0x3F6A8FB6`。当前实现以 deterministic binary64 重放可观察的运算顺序；原版 x87 的有效精度仍未由 runtime 确认。Default CRT 初始化 PC53 已由静态核查确认；renderer 执行时的 control word 与 DLL 环境仍未验证。

renderer 对曲线端点 profile 分别重建 P0/C0/M 与 M/C1/P2 两半，不通过 body control aliases 强制退化为直线。采样数为 `max(2, trunc(L / trunc(2 * base_scale)))`；本工具 base scale 为 16，分母为 32。先以 t=0、0.25、0.5、0.75、1 的四段弦长之和计算 L 并决定 n，再令 h=F32(1/n)、t_i=F32(i*h) 求内部点，显式端点保持不变。AA1/2/4 采样与 DPI 相关的 bodyStep 分开计算。native bounds 加入活动控制点并取 max+1；实际采样点另做安全预检，同时受聚合 point/work 预算约束。整块无点时的 `5DD880`/`5A5030` fallback 仍以存储 span 的 center/control/width 做 analytic predicate；profile point 用于扩展 bounds，不参与该 center predicate；fallback 还保留 native gate，block 的宽或高至少一项不大于 `2 * half_width`。`ShapeToolSession::update()` 只替换暂存 contour packet，不写像素或 history；`finish()` 才在普通、marked visible、normal、same-DPI 32/64-bit raster owner 上提交；Hraw<16走thin整数mask直接覆盖，Hraw>=16才渲染AA2空白图并以CommonCopy3/Blend写回。Selection 只裁最终写回。Thin mode 先按 stored bounds 求 clip，再通过 `native_mask_contains` 检查访问到的 carrier bits；逻辑 bounds 外不写，落在物理 carrier 外的点保持 native unvisited 语义，masked-null backing 会在预检时拒绝。Generic `RasterSelection::contains()` 的精确 mask membership 不变。Fill 与 outline 同时启用时，host 先以未扩展 raw Model bounds 做 selection-bounds门控：left/top 为 raw/16 向零截断，right/bottom 为 (raw+1)/16 向零截断后再加1。bounds完全不相交就整项 no-op，门控通过后才进行 fill 和 thin/AA outline 的逐点 selection test；即使 bounds 相交但 fill coverage 为空，outline 仍可能继续。撤销、取消、过期结果处理、CEL 重开和图块存储核算沿用椭圆路径。当固定均匀线宽的 raw half-width Hraw<16（full width<2 pixels）时，SHAP 使用同DPI native mode1 integer mask 直接覆盖目标；32-bit 从 material 高字节取样，64-bit 保留完整16-bit字。Hraw>=16 继续走 AA2/Blend。薄笔路径读取原始 Model bit0/bit1 的线/二次曲线标记，不因跨度 control alias 强制改成线；端点 profile 只扩展 native bounds，不绘制 profile curve。tiny ellipse 仍保留全部八个二次 Model，允许退化/塌缩跨度沿此薄笔路径产生 native pixel。公有 `shape_outline_geometry()` 仍保持旧 AA2 正长度/alias 语义。变量线宽、scaled-DPI、8-bit source 范围尚未验证，与非 normal target mode 不在当前 admission 内。alpha=0 时跳过缺失 tiles，并在 clip 内按整个256x256物理 tile做 alpha-only Optimize，因此可能删除目标块中选区活动像素之外的 latent RGB。Selection 以存储 bounds 裁剪 native clip，carrier 内逐访问 mask bit gating；bounds 落在物理 carrier 外的点不访问 carrier，masked-null backing 在 work preflight 时拒绝，普通 `RasterSelection::contains()` 的精确存储边界语义不改变。CreateFill 使用冻结的 runtime `Color64`；启用的 line/fill Color64 已按 active-plane material projection 执行 depth=1 pure-white RGB 的 alpha clear；这不表示 depth=1 raster 已受支持。CLI 的 `--fill-color64` 不会自动启用填充，需显式设置 `--create-fill 1`。fill-only、outline-only 与 fill-then-outline 共用一次原子 publish/history，填充先覆盖（透明颜色也会写入），outline 随后依宽度走 thin direct overwrite 或 AA2 blend。普通 AA2 路径若逻辑像素无差异则不留 history；thin 路径按 tile presence 或完整 tile bytes 的变化报告 performed，即使 changed_pixels 为 0 也会记录一次 history 并标记 dirty。SHAP 已有独立参数 provider 与 QSettings 持久化；Canvas 新 core、gesture phase、原版 ruler、mirror 尚未接线；GUI仍是简单拖动的四线空心矩形，活动工具入口保持29/34。

## 灯箱移动与文字

LTMV 和 TEXT 有专用生产工具入口与选项。LTMV 输出 manager 对齐/变换与视图补偿；TEXT 提供三个输出分支、独占临时对象/编辑预览、typed history、字形缓存及 UI 保存重开。原版指令、现代重建策略、资源限制和复现命令见[Light-table/Text Contract](light-table-text-tools-contract.md)及[中文镜像](zh/light-table-text-tools-contract.zh.md)。灯箱CPU源准备、变换AABB定位/rawclip、COW缓存及显式内部64位profile见[灯箱渲染合同](light-table-render-contract.md)与[中文镜像](zh/light-table-render-contract.zh.md)；生产set固定32位。[Headless字体后端](text-font-backend-contract.md)及[中文镜像](zh/text-font-backend-contract.zh.md)已接child=document DPI/owner density0..100普通Text/Indication的core合成、preview和显式CLI render，保留负局部origin、原版ReadString条件搬移及原子缓存发布；[Raster Export](raster-export-contract.md#text-mask-materialization)另已接普通Text/Indication双mask、owner部分浓度、mixed child DPI、旧裁切页面覆盖及真实CEL/DGA CLI；[普通Text图层转换](layer-plane-workflow-contract.md#ordinary-text-layer-conversion)已接四target、target-DPI双mask及32/64直接写；普通显示已支持有限正owner DPI不同于document，并忽略child浓度/mode/固定色及Adjust RGB，Preview保留owner2/4栈停止；普通显示owner部分浓度已接独立glyph→leader、32/64 terminal及saved-child计数/归一化；LightTable已另接显式Qt正placement Text源、部分浓度/mixed child DPI、root copy/straight及后置row浓度；同一Qt LightTable profile的Ruler32/同DPI/density100-mode1 source缺口已闭合：接通有界normal2 cache，fresh白A0与共享账本，Ruler不计root count但消费全局copy（含A0覆盖），单次Adjust后整篇决定straight，再后置row浓度；同profile的Shape32/同DPI/density100-mode1 source缺口已闭合：stored Line/首Face分别flush、solid/gradation/Texture及共享准入；Shape空/null仍计root count，单child sole-owner消费copy及fresh白A0，Adjust单次查表，整篇straight后独立row；同profile的Temp32/同DPI/density100-mode1 normal1 source缺口已闭合：沿62F4A0重绘document-sized temporary，raw XY进入几何、owner尺寸不裁范围外LC、四Pure/Vert alias及LC材质、共享准备账本/root copy/单次Adjust/后置row，缺carrier按原版无null gate安全拒绝；普通Line221/Vert244同profile的normal1 source缺口已闭合：同target-sized重绘及LC材料、四Pure/Vert alias与完整共享准入，不复用Common/Raster8 display cache，单次XY/Adjust和独立root copy/row；Paint212/Select208同profile的normal1 source缺口已闭合：document-sized重绘、逆child/LC与正序全部Face直接合成、六child与完整隐藏/材料/query共享准入、Face-only也延迟Texture解压，child仅visibility影响、212先强制density100，root copy/单次Adjust/后置row独立，缺carrier安全拒绝；同profile的AA2 quality source缺口已闭合：五参数显式Normal1/AA2选择保留旧Normal1 symbols及第四参数{}调用，直接Line/Vert/Temp/Paint/Select用flag200路线，Paint两quality均joint/deferred，Ruler/Shape cache不受影响，PreviewOptions新字段要求C++ consumer重编；app quality偏好/UI接线仍独立；同profile的矢量owner浓度/mode source缺口已闭合：七owner的effective density0..100/数值mode1..5在resolve后单次typed转移，owner2局部opaque100忽略copy，其余fresh child-mode1 normal；owner5不白键、mode3不推定UI含义，global root copy/straight与后置row独立，212强制density100，density0完整隐藏/材料准入及取消，Ruler/Shape null跳过与直接carrier安全拒绝不变；同profile的直接owner64 source缺口已闭合：Line221/Vert244/Temp/Paint212/Select208的serialized32/64 owner两quality均重绘actual target32，材料取target高BYTE且旧carrier backing仅保存/恢复，不走64→32 cache缩减；共享target32计费及完整隐藏/deferred准入，scalar/单次Adjust/root copy/straight/后置row和safe null边界不变；同profile的Ruler/Shape owner64既有cache source缺口已闭合：carrier继承owner32/64并按实际深度normal2 resolve，WORD材料/flush及低BYTE收窄保留，经64DE10转target32；A32768在density1/50为A1/63而非BYTE A128的A2/64，单次Adjust/root copy/straight/后置row独立，八字节完整白A0块及padding共用累计预算/取消，null完整准入后跳过；mixed DPI和动态刷新历史仍独立；同profile的平移Paint/Select材料source缺口已闭合：同DPI非零raw XY接原版affine矩阵，几何平移而gradient查询global target raw，Texture按N*T复合逆矩阵后截断/repeat；两owner depth/quality、两Face alias及Face-only/mixed共享deferred query/累计准入，XY0无matrix和stored Ruler/Shape local cache独立，单次Adjust/root finish/后置row不变；mixed DPI仍独立；原生整篇域外混合graph仍拒绝；普通image/CEL缩略图另已接mixed child DPI的绝对双mask、owner相位失效及prepare_image/CLI；普通Preview已接独立零placement定位、bitmap/view-U双裁剪和非零source offset；LAYP仍彩色绘制全部可见普通Text/Indication child，不限active身份或child mode，保留owner2/4栈停止；print完整路线仍独立；CEL MotionCheck已接显式Qt字体、正placement双mask、部分浓度/BG/LightTable和live/lazy快照及真实CLI；Text/Indication加canonical General七深/原生DPI分派的print intermediate已接有界NotPrint、隐藏owner/child可见性、Text零placement/General rawXY、mask/RGBA/RGB24/defaultskip、1位2/4/8倍采样、opaque/white-key和白纸raw RGB及实际QImage consumer；普通Line/Vert-Line另接owner32/64/同DPI、exactVert的normal2 Common/Raster8 cache（64沿原版source8 default skip保持fresh白A0）及单次owner浓度/XY终端，保留mode2 opaque、mode4不停栈和null-cache跳过，完整隐藏graph/累计预算；原版print消费既有normal1/2 cache，AA选择不据此认证；Temp32/64/同DPI另接四个Pure/Vert alias的normal1 LC彩色cache、逆LC及alpha0保留，无Common-mask归一化，与Motion AA2独立；安全Adjust另接完整saved栈RGB表、scope和General/Line/Temp单次terminal，Text及present低深叶子忽略；Line/Temp私有fresh-load cache补齐全部透明白物理块及padding，支持opaque带表present终端，原版动态partial-refresh历史仍独立；Paint/Select32/64同DPI另接六种LC/Face child及有界AA2材质cache，单次外层浓度/XY、隐藏完整准入和null跳过；全部mode在resolved cache单次查表，fresh-load每逻辑块透明白backing使opaque带表走present终端，原版动态刷新历史独立；Ruler32同DPI另接normal2缓存，按物理块重置Common材质、正序LC/circle继承，Line companion仅所有权/借用，fresh白A0块和单次外层owner/Adjust终端；Shape32同DPI另接normal2缓存，正序command按Line→Region首Face分别flush，companion仅所有权而不独立绘制，fresh白A0块后单次外层owner/Adjust终端；隐藏完整准入、延迟材质准备与累计storage/work共享前序owner账本；Frame Origin/Camera另接独立正序CPU/QImage后置pass，保留自身owner/child可见性、preference高byte颜色、opaque outline与shift8 alpha64 helper；content alpha保留到Frame及白纸finish，最终尺寸Qt输出保持Frame 1px，无Frame缩放保留原opaque像素；plan/遍历/adapter buffer共用账本；Ruler/Shape owner64打印cache缺口已闭合：同DPI按actual32/64 normal2缓存及八字节预算，carrier匹配深度后经64DE10非copy转target32，WORD A32768/owner50纸色192区别于BYTE191；hidden owner仍打印、完整隐藏/材料准入、单次Adjust/null跳过/fresh白A0 edge与late取消不变，alpha63保留至Frame后raw白纸结束，实际QImage及无Frame缩放已接；Paint/Select owner64打印cache缺口已闭合：同DPI actual32/64 normal2材料/每child flush后经匹配carrier转target32，Paint212保留保存浓度且不导入reference强制100；WORD A32768/owner50纸色192，跨partial-child低BYTE收窄保留fresh白A0；八字节cache在Texture解压前计入累计预算，严格child metadata/隐藏完整准入/单次Adjust/null/取消及实际QImage不变；Temp owner64打印cache缺口已闭合：同DPI actual32/64 normal1 LC cache及匹配typed carrier，WORD compose后A0 RGB（含全black）保留，opaque/inverse与fresh白A0可区分；四alias及saved profile、隐藏完整准入/null、单次ownerXY/浓度/Adjust及八字节累计成本/取消/QImage不变，普通output/Motion/LightTable/AA2不受该私有发布政策影响；Line/Vert owner64打印cache缺口已闭合：fresh owner helper实际64而Vert helper恒8，同DPI63C4A0拒绝source8写WORD，故完整非零mask仍保留白A0；650B10对fresh白A0两个DWORD假alpha255/0均跳过；normal透出下层，opaque2白/inverse黑，完整隐藏准入/null/八字节预算/真实mask与cache取消/QImage保留；普通display也按actual32/64准备，64保留Raster8转WORD的白A0终端；Temp高DPI打印cache缺口已闭合：owner32/64及exact document×2/4/8仍按实际ownerDPI/WH/深度完整准备normal1 cache，匹配Layer/Plane/Raster DPI后进入仅source1的缩小wrapper，RGBA全mode不出色、不opaque补白且不消费表；同DPI独立终端不变，完整隐藏/材料准入、真实曲线step、八字节累计预算、空块/late取消及QImage保留；Line/Vert高DPI打印cache缺口已闭合：owner32/64及exact document×2/4/8按ownerDPI/WH/深度完整生成formal cache与真实Raster8，内层sameDPI保留32Common色/64defaultskip，外层仅source1缩小wrapper使RGBA全部mode不出色且不opaque补白；exactVert、完整隐藏/profile准入、八字节预算、真实mask/cache取消及QImage保留；Ruler/Shape高DPI打印cache缺口已闭合：owner32/64及exact document×2/4/8按actual ownerDPI/WH/深度完整准备normal2 cache，local raw8材料不借用reference矩阵，外层source1缩小wrapper使RGBA全mode不出色且不opaque补白/查表，下层及Frame独立；完整隐藏/deferred准入、八字节累计预算、真实Texture/cache取消与QImage保留；Paint/Select高DPI打印cache缺口已闭合：owner32/64及exact document×2/4/8按actual ownerDPI/WH/深度完整生成normal2 LC/全部Face cache，严格child metadata相对owner或native DPI×16，local材料及eager/deferred Texture准入不变；外层source1 wrapper使RGBA全mode不出色、不opaque补白/查表，下层/Frame独立，八字节累计预算、真实Texture/cache取消及QImage保留；矢量打印其余DPI比例缺口已闭合：Line/Vert/Temp/Paint/Select/Ruler/Shape actual32/64准入通过完整context/graph/材料/资源证书的有限正ownerDPI，保留ownerWH/深度/local材料及严格child tuple；非同DPI除2/4/8沿source1 wrapper skip，其余−4/−5/正selector/±99均default无写入，含相邻ULP及mode2/Adjust，不封下层且Frame独立；curve-step/documentDPI界限、完整隐藏/deferred/预算/取消/QImage不变；General LAYP-on打印core/QImage缺口已闭合：显式LayerPalette会话保留旧Color默认，active owner及可见mode4 child接全七depth/有限正DPI分派，sameDPI 1/8/24/32按actual cursor固定DWORD灰叶、64按WORD灰叶、2/16和其他DPI跳过；owner2不强制浓度、presentA0/浓度0黑而missing白，Text/Frame独立；target/source256片段重设cursor，owned跨行/padding保留，越payload严格拒绝，完整隐藏metadata/预算/取消/actual字体/QImage及关闭字体能力分支已接；Line/Vert/Temp LAYP-on打印分派缺口已闭合：既有actual32/64和strict child证书下，完整hidden/null准入、实际mask/cache/白A0块与累计预算/取消后，普通Line221/Vert244省略最终转移；Temp20000200豁免global LAYP后保留normal1 LC彩色/WORD A0 RGB、单次ownerXY/浓度/opaque/Adjust及DPI默认skip，不加active child门控、不走General灰叶；CEL/DGA、下层General灰度混合、actual字体/QImage与关闭字体能力已接；Paint/Select/Ruler/Shape LAYP-on选择分派缺口已闭合：四owner共用62E720，非活动或有效非mode4 child在完整existing graph/normal2 cache/材料/白A0块及累计预算/取消后省略转移；活动空/无效child或mode4矢量child在cache-null/visibility前安全拒绝，全部准入child及companion RTTI均非CRasterPlane，不能拿resolved32/64 cache伪造灰源；保留strict Paint证书、下层General/Temp/Text/Frame、CEL/DGA、actual字体/QImage及无字体分支；有界NotPrint core/QImage consumer缺口已闭合：新增显式family span保留旧symbols/空列表默认，完整32位owner匹配及重复/未知/顺序集合语义沿既有现代安全修复，不重现原版首项nonmatch死循环；保留原source/current index与完整Adjust绑定（排除Adjust仍有效、排除nonAdjust仍消费one-shot），被排除vector完整cache后不转移且不触发LAYP选择，Text payload准入但不字体，Frame实际无plan；4096/查询预算、真实membership/WORD取消、实际字体/无字体/QImage缩放及全排白纸已接；LightTable Ruler/Shape cache mixed-DPI source缺口已闭合：显式Qt profile保留actual32/64及有界finite-positive ownerDPI，按owner WH/depth/DPI完整生成normal2 cache/白A0块，非同DPI沿source1-only wrapper或default全部不转RGBA，不opaque补白/查表/copy；packet+2C1绕过LAYP、copy+30不越DPI gate，Shape仍计root而Ruler排除，source straight与row独立；隐藏/null/deferred材料、八字节累计资源、真实末块/Texture取消、CEL/DGA、None隔离及实际字体/root/row字面量已接；LightTable Line/Vert/Temp direct mixed-DPI source缺口已闭合：owner32/64及四Pure/Vert alias在Normal1/AA2按target32/owner-target比例重绘，逐步NULL/affine量化、缩放XY和inverse截断保留，完整隐藏准入/累计成本/取消、Adjust/root/whole-source/row顺序已验证，详见[合同](light-table-render-contract.md#line-and-temp-reference-dpi-redraw)；LightTable Paint/Select direct mixed-DPI source缺口已闭合：owner32/64在Normal1/AA2按target32和逐步S/M重绘LC/Face，zeroXY及affine材料query保留reciprocal round trip、Texture固定1/16 inverse次序，完整隐藏/deferred/query/累计成本/取消及Adjust/root/row已验证，详见[合同](light-table-render-contract.md#paint-and-select-reference-dpi-redraw)；普通display及direct image的mixed DPI见矢量坐标合同；证书外LAYP Raster child及动态cache历史仍独立；其余owner/child域及LAYP-on print、非普通owner物化与runtime/platform验收仍独立。

## GRAD 光栅路径

`GradationToolSession` 提供 headless raster 会话；`paintman_process gradation` 使用 owner-local raw 1/16-pixel 轴，并可从 `Tool/GradationTool/pref.pff` 读取 stops、Type、AngleLock、Add 与 DitherChoice。Type/Dither/Angle 在 session 构造时捕获，释放时读取 live Stops/Add；目标、选区与 Length 原始 IEEE 元数据变化会阻止过期写回。当前 core 限 visible/marked/nonbusy normal、同 DPI 32/64 raster，不等同原生 query gate 完整等价。Add 0 按 mask 覆盖写入；Add 1 在保存的裁剪矩形上执行 native negative-space 合成，包括 mask-off transparent-white scratch，不做 alpha Optimize。完整非空矩形即使像素相同也产生一次 history。GRAD active Type 1/2 material 现在也可作为受限 persistent Paint face 投影的一部分；其 archive ownership、stop算术与32/64 writer边界见[Vector Paint Contract](vector-paint-contract.md)。

Paint `0x21200000` 与 Select `0x20800000` owner的Paint子plane另有矢量GRAD分支（原生`5F3270`/`5F3430`）：不写像素，而是先分配一个新Gradation与按stop顺序的独占GradNodes，再替换目标Face材质（Face flags `(old&0xFFFFFFF2)|2`，共享旧材质保留，最后引用时释放）。app flags bit0（默认1）为空间选择：无选区时选全部非空outer Region；state1由GRAD专用factory转为完整物理carrier矩形；state2/3按普通包；state4需真实cached 208包；选区几何经一次selection-to-target复制成为持久切分。bit0清零时按plane标记选全部非空outer Region或`0x10000` marked Face。矢量Add休眠；whole/marked零目标仍分配并按stop正序释放orphan，GradNode high-water保留，属于无history的仅存储变化。`history_dirty`为原生`450C30`的16单位padding后的保守floor/ceil投影，原生history重放的像素投影未证实。`GradationToolResult`/`GradationToolSession`在macOS arm64由72/760增至88/792字节，C++调用方需重编；CEL/PFF格式不变。详Select208沿真实Paint child owner/Border/material池复用同一后端；owner/child marked不参与query，flags[3]仍控制Face-mark选择；双别名32/64完整CEL/RGBA及真实CLI覆盖。见[GRAD Core Contract](gradation-contract.md#vector-paint-targets)。Shape40002000/combined40000002的GRAD子项已补齐：非零child scope下marked Shape正序、逐occurrence独立新材质、首Face、新先旧后与稀疏H、共享旧材质释放、无空间converter/materializer；scope1零命中以安全快照记录history并截旧Redo，scope0无history。edited first-Face/旧材料限current combined owner，完整material reciprocal为现代安全边界；direct/Session/真实CLI、32/64完整CEL/RGBA/PNG及UndoRedo覆盖，未运行原版或设备。详[Shape GRAD合同](gradation-contract.md#vector-shape-targets)。工具 UI与pointer/view lowering仍未接入；Shape GRAD见独立目标合同。

## BFIL 连续填色

`ConsecutiveFillItem`、其 RCRegKey field codec 与 `paintman_process consecutive-fill` 提供 headless BFIL 批处理。行按顺序运行，非零 `Done` 激活该行，document坐标扣除owner原点后传给既有Bucket求解器；每个可执行owner按family表与双字段select/check筛选，并使用 ANYBIT 最后匹配的目标plane。处理不会消费共享 `RegionSelection`，native同值像素和扫描矩形内tile洞也按原有物理回写行为处理。一次成功的适格目标访问产生单条 PreserveCurrent history，即使无活动行或逻辑像素未变。

PFF codec读写 ItemType 23 `CBatchConsecutiveFill` 的RCRegKey字段片段，不虚构BFIL magic、24字节row dump或BATP外层。CLI通过 `consecutive-fill-prefs` 编辑片段，再用 `--prefs` 加载；显式 `--fill-row`/`--fill-family` 参数覆盖偏好。来源预算、live provider借用、cancel/stale、原子发布与命令示例见[Consecutive Fill Core Contract](consecutive-fill-contract.md)。当前实现是无UI的headless路径，不增加29/34工具入口；原版窗口/指针采点与native light-table生命周期不在此API内。

BFIL对Paint矢量owner（`0x21200000`，32/64位，原生16倍target plane）也有有界worker：无活动行或无匹配plane时直接完成并保留单条history。种子按Border Region物理顺序以原始span与保存的Loop/Model门限查询第一个命中Region；空或反向的保存outer框表示exterior成员资格，holes仍排除；outer memberCount为0时不直接写Face。每行依次执行：LightColor按序取第一个alpha WORD非零的样本；种子Region无Face时，矢量LightLine按源顺序从Paint源owner复制第一个命中Region的几何，再选取最后命中的目标Region；非零close gap进入原生driver：正值经快照、split/connector或特殊替换、交点修复与Region重建；负有效raw值不生成connector，保留seed Region，仍取第一个返回命中并执行Face写入与pending materialization；随后在Face指针顺序中找target plane的第一个Face，以`(old&0xFFFFFFF1)|1`与完整raw Color64重写，或按原生最小空闲ID新建Face；Gradation/Texture按原生backlink规则detach并在最后引用时释放。Include1默认WholeVector0把与种子Region严格重叠的可见pure Line按成员Region类别切成连续run，过渡处重建保留端点CP并增量更新MC缓存，再按写入前Face颜色或启用键改色linked `0x21120001` Line。最后对pending Region执行公共边界materialization：材质等价、未outlined且未marked的边界按原生BFS/角度前驱遍历溶解，并做≥150°的同Line MC合并。`Layer::runtime_vector_high_water`保存各pool live H，跨命令、snapshot、Undo/Redo与普通保存保留，从不序列化。Vert-Line LightLine源、raster LightLine几何复制、非整数平移与跨pool page指针序拒绝；原版runtime未验证。`changed_pixels`只计raster写入，`storage_changed`包含拓扑与材质变化。详见[Consecutive Fill Core Contract](consecutive-fill-contract.md)。

## BatchSet 文件目录与执行

`BatchSetArchive` 保留完整根目录树，并为 root、list、Input/Output 与 BFIL 字段建立 typed projection。磁盘布局是 `pref.pff`、`BatchListN/pref.pff`、`BatchListN/BatchItemN/pref.pff`；原始未知记录、未知 item leaf、孤立文件、过期目录和空目录随目录快照保留。保存同一路径时要求载入时的目录 generation 匹配，并在 macOS 用同父目录的 staged-tree exchange 发布整棵候选目录。

`batch-set-prefs` 建立一项自定义 List，按 Input kind 1、BFIL kind 23、Output kind 2 顺序组织。它接受互斥的重复 `--batch-input` 显式文件，或重复 `--batch-folder` 文件夹。显式输入可选择 Source0/Output2 原位保存、Source0/Output1 basename镜像，或配置编号字段的 Source0/Output0 flat numbered output；文件夹输入在省略 `--batch-output` 时走 Source1/Output2，把递归发现的每个文件按原路径覆盖保存（重复或重叠root逐次重新读取当前文件，保留实际CEL/DGA magic）；指定输出目录时走 Source1/Output1 镜像相对路径，或配置同一编号字段走 Source1/Output0 flat numbered output。文件夹编号在所有roots间共享序列；有eligible文件的root会在首个保存前创建发现到的全部相对目录（包括空目录），即使文件本身平铺输出。根按参数顺序处理，root内按文件系统发现顺序深度优先。扩展名可用 `--batch-extension cel|dga` 指定（需要显式输出目录），省略时保持默认 `cel`。编号候选在运行前整体检查并拒绝目标冲突，各文件独立原子发布；`batch-set-copy` 复制原始目录与未知文件。命令、编号格式、限额、原始 PFF 保留、路径约束和 failure boundary 见[BatchSet Directory Contract](batch-set-contract.md)。该文件工作流不是34项活动绘画工具之一，也不增加29/34入口计数。2026-10-13已完成Windows原生文件/目录适配和生产CLI专项（GAP-P01）；现有目录替换使用两次rename与失败回滚，NTFS及路径边界见[BatchSet合同](batch-set-contract.md#windows-behavior-checks)。

## FRMV 画框移动

FRMV 现提供受限 headless Document API 与 `frame-move` CLI。它只接 ordinary FrameLayer 的 Origin/Camera plane：Origin drag仅平移world position，numeric position与Cancel会按投影packet把隐藏scale/angle规范为100/0；Camera还支持scale与angle。两者共用geometry、五种按effective page margins对齐的preset、pre-mapped drag，以及modal accept/cancel；Accept增加一条history，Cancel不增加history。CLI按参数顺序执行position、preset、drag和Camera numeric actions，支持取消并将结果写到指定CEL/DGA路径；输入与输出路径不同时保留输入，同路径时成功写入会覆盖该路径。当前current plane可由 `--layer`/`--plane`覆盖。核心类型、Origin/Camera field ownership、native source arithmetic、dirty/Undo/Redo、resource admission与CLI JSON见[Frame Move Contract](frame-move-contract.md)。FRMV没有私有PFF settings或默认快捷键，不增加29/34 selectable count；Canvas overlay、handles/hit testing、pointer/view/autoscroll mapping及frame drawing/export仍未实现。

## VPMV 灭点移动

`Document::begin_vanishing_point_move()` 开启VanishingPointPlane modal session，支持目标命中、Alt删除、空白新增、绝对位移拖动、header参数修改、accept/cancel与一条完整参数history。仅空白新增受10点限制；加载超过10个点后仍可编辑。首次Begin物化原生有效字段并置dirty；Cancel恢复该有效参数副本，不新增history且不清dirty。gesture release仅结束拖动，不提交session。`paintman_process vanishing-point-move`以ordered press/move/release/click/settings/set动作提供headless入口。实现不增加 selectable tool，工具数仍29/34；完整API和source边界见[Vanishing Point Move Contract](vanishing-point-move-contract.md)。Core按投影中心执行8x8半开命中；缺少的是window/Canvas到view坐标的映射、autoscroll适配及native dialog UI。

Score CSV headless command `score-csv input.sxf output.csv` 编码两组完整 exposure banks 与 Voice，使用 `share.sys` 原始资源字节和有限 native byte projection，不改变源 SXF、path binding、dirty state 或 history。它需要独立 `.csv` 输出；消费 layer name 中的 CR、无效 Score 布局和超预算输出会在发布前拒绝。普通SaveAs UI与CP936 layer-name投影已由GAP-W02接入；没有原版CSV runtime golden或任意ACP兼容。详细字节规则见[Score CSV Export Contract](score-csv-contract.md)。

## 持续开发目标

用户已明确要求持续完成 PaintMan 功能复刻，并在开发过程中分批提交后继续。当前优先实现可验证的 headless core 和 production CLI 功能；使用 macOS 进行 build 与 focused functional validation，不在 FreeBSD/Windows 上开发或验证，也不做 UI 测试（UI 接线与交互验证留到后续阶段）。代码与原始文档未覆盖的事实可用静态资源/IDA evidence 探查；没有直接证据的行为保持明确未知。矢量颜色元数据与受限纯线渲染路径已进入 Document；后续按摄影表/结构操作、生产数据语义、共享文档与视图、连续上色流程及其余工具目标族推进；已完成项不重复实现，未核验项不得推测通过。

每个切片记录实现范围、原版依据、macOS 测试结果和剩余限制。保留现有未提交工作，不覆盖用户原始素材，默认只做后台构建及 headless 测试，不操作前台桌面或更新正在使用的部署包。按用户授权分逻辑切片提交，不推送；未执行的 Windows、FreeBSD、原版 runtime 或设备验证明确标注。远程凭据不记录到仓库。

## 目标与验收口径

以 Windows 中文版 PaintMan 6.6.0 为行为基准，面向 macOS arm64 与 Windows x64。本文按工作流记录已有实现和剩余验收，不把静态逆向结论、合成测试或单个原版样本扩大为完整兼容。

公共命令、活动工具、滤镜与文件操作注册表是目标范围索引，表中数量不代表已实现数量。命令和工具标识见[注册表](../include/retas/registry.hpp)。现代色盘集合、目录胶片和独立桌面视图等用户扩展，与原版数据和生命周期契约分别验收。

UI 生命周期：gesture baseline 保留原文档 owner/generation；菜单执行先结算共享文档视图。回调销毁、重绑、额外提交或新手势会中止外层编辑；合法 SPFL 自身提交可继续。两方向重绑均在回滚后刷新原文档视图。

LayerTree 第二列支持选择参与移动的图层，点击或拖过行均可操作，current owner 不可取消。名称切换编辑目标；选择当前 owner 的子 plane 保留图层多选，选择另一 owner 的 child 先替换图层选择再切换 plane。选择不产生 history/generation/dirty；加载时对 layer 与 plane 集合分别清除 current 之前的 markers、设置 current=1，并保留之后的 raw markers。AX 将 root 及当前 owner 的 child 第二列公开为 checkbox，其他 owner 的 child 保持只读；viewport Ungrab 取消旧拖选及尚未释放的眼睛点击。

像素编辑及保留同一对象集合的元数据编辑使用 `HistorySelection::PreserveCurrent`，提交、Undo、Redo 保留当时的 current layer/plane 及全部 `flags[2]`；后台副本发布前重新合入最新选择。图层新建／复制现使用 AddLayer 存在历史修复 current／marker，图层／平面重排使用 permutation 历史；粘贴、删除及分离仍保留快照选择路径。

`LegacyCanonical` 对 1bit plane 沿用原版 plane writer 的 Optimize：全零 tile 与仅 logical edge 外 padding 的 tile 删除，存活 tile 保留完整 latent bytes；因此 mode2 透明洞在 canonical 重开后可能变白，2x latent-only 尾块可能消失。decoded `pixels_changed=false` 的 1bit plane 拓扑变化也会规范化，ExactRaw 继续原 byte replay；纯 encoder 不修改 caller。重编码保留 offscreen section 后的 family suffix；offscreen 内部未知扩展、原版 save 的 live topology 修改与刷新时序、LUT、native cache blend 与全 true-color DPI 仍未完成。

原版异步序列保存过程中选择 marker 的具体序列化时点尚未闭合；当前两次采用最新选择只保证重建版发布行为一致，不代表该时点已精确复刻。

LYMV 的方向键 ±1/±10 是 view pixel，经 `D(Pnew)-D(Pold)` 得到文档增量；200% 下映射为零仍推进 raw point phase 并在方向键释放时提交该组。Canvas/MainWindow 已接所选 raster layer 会话与共享 phase；按下时冻结投影、viewport size、owner/generation、选择与可移动集合，松开指针不重复取样。`NativeViewport` 表达普通 identity 的整数 center/scroll/focus；`NativePointMap` 保留 20.12 matrix 的 32 位 wrap、算术右移与 `rtMulDiv`。实际 Canvas 能无损表示该普通原版状态时复用此核心；小数或越界平移使用冻结 inverse 加 legacy rounding 的重建扩展。现有 Zoom 指针锚点、Reference 小数同步及 SWAP 保持原视图策略。其他移动目标与量化视图的范围见[GAP-T05工具合同](gap-t05-tool-contract.md)。

LYMV 提供 Grid 目标及 public `VIEW_GRID` 40145：文档会话拥有独立 Grid，默认原点 0mm/0mm、主间距 10mm、细分 4；支持拖动、Shift 锁轴、方向键及 raw phase 分组。原版 Grid 的 `+60/+78` 是原点，`+100` 是主间距。显示按物理原点、native adaptive spacing 的 `100*zoom` 系数及 legacy rounding 计算，Qt 颜色/线条风格尚非原版 pixel golden。

Grid history 仅记录 cached-point delta，重放时调用移动换算，保留当前间距、细分和 support gate；不会改变普通 dirty 或进入 CEL。普通内容/结构历史保留 Grid；Save 保留当前会话，关闭重开恢复默认，Revert 保留全部 Grid 字段但丢弃旧历史。后台发布重新合入当前 runtime；SWAP 将保留的 view 显示位投影到目标文档 gate，包含 false 对共享视图的影响。菜单 Undo/Redo 在取消回调删除窗口、重绑或启动新手势时终止旧操作，Revert 拒绝确认期间出现的新修改。

public `EDIT_GRIDSETTING`（40091）：固定 cm 间距、整数细分、五个页面原点与“移动原点”开关，支持模态实时共享预览。数字输入保留原始文本与初始化空值回退，按原版解析数字前缀、失焦修正和 IDOK 例外；单按钮竖向滑杆支持四按钮、方向键、Page、Shift 滚轮及原版整数轨道映射。数字编辑、滑杆步进和键盘处理均在 Qt 内部修改结束后发布预览，避免回调关闭窗口造成控件自删崩溃；捕获丢失后悬停不再改值，焦点离开 popup 不回滚已生效数值。

Grid Settings 取消恢复 typed packet 并重新换算 cached point；只有 stored X/Y Length 改变才产生 Grid history，间距/细分独立修改保持 redo 和 clean 状态。撤销仅重放 origin cached-point delta，不撤销当前 spacing/subdivision。共享 gate 重新启用会刷新同一画稿的所有视图；入口 view 已可见但 gate 为 false 时保留原版例外。新 Grid 操作或显式可见性修改优先于旧对话框清理，未相关的 artwork 修改不会被预览取消覆盖。重建 `grid_generation` 用于会话所有权，不等于原版 Grid 本地 `+90` 计数。

Guide 的连续坐标转换 core 已补齐并有独立向量：先扣 drawable origin，加 wrapping scroll-center，按 binary64 20.12 matrix 和 zoom 顺序转换，再执行 legacy rounding；现有整数 LYMV mapper 保持独立。Guide runtime/history、LYMV 整体移动、ruler 拖建及单条编辑/删除 UI 见下文；量化视图范围见[GAP-T05工具合同](gap-t05-tool-contract.md)。

文档拥有独立的 Guide runtime（默认空、enabled=true、0mm typed origins），接通 public `VIEW_GUIDE`（40129）及 LYMV Guide 目标。整体拖动、Shift/方向键和 raw phase 使用现有 provider，空集合也可移动 cached point；每条 Length 根据 orientation 换算为 mm，common typed origins、记录次序、orientation/marker 保留。Guide 覆盖整个 drawable/client，包括画稿外区域；Qt 线条颜色/active marker 呈现尚非原版 golden。显示位独立于 shared gate，duplicate 不投影 gate，SWAP 只投影保留的 view flag，Save 保留 runtime，Revert 深拷贝完整 runtime 并清旧历史。

Guide 单条 Created/Removed/Modified 使用独立 core history。原版 `capture(-1)` 只抓 marker 非零记录；Created 首次 Undo 惰性捕获完整逻辑记录一次，Removed 前向插入/删除，Modified 仅覆盖 Length。插入逐次 clamp，删除保持原索引、越界 no-op，不修正后续索引；回放强制开启 support gate。创建/单条编辑置 document PushModify 独立 dirty 标记，Undo/Redo 不清除；正常 Save 清除后，Guide Undo/Redo 也不重新置脏。LYMV Guide 不置此标记。异常 RCLength sentinel/padding 与原版失败后部分状态仍不作兼容承诺。

Guide 预览按独立 generation 和 Length 校验所有权：无关像素提交仍保留，同时回滚未提交的辅助线；发起视图重绑后，旧文档的其他视图也重新绘制。批量换色在结算前冻结 owner 集合，拒绝回调删除/rebind 或新提交；后台处理与序列保存均拒绝仍进行中的新手势。写盘后的 runtime 转移与文档发布使用连续 noexcept swap，避免复制 Guide 数组在写盘后分配失败。进度窗口及状态接收者改为弱引用管理，父窗口/面板在回调中销毁可安全结束。

public `VIEW_MEASURE`（40128）和左/上 22px 标尺。开关为每视图瞬态状态，默认关闭；可表示的 native viewport 保留整数 focus 并裁剪 scroll，小数 pan/zoom 沿用连续中心扩展。标尺固定毫米、使用 `BaseInfo::dialog_dpi`，零点读取 Grid typed origin，即使 Grid 隐藏/disabled 也生效；保留原版候选步长、major/minor 周期、正负两个 pass 和 int32 multiply wrap。绘图、Guide、damage、缩放适配/锚点、LYMV 和 SWAP 共用 drawable 几何，交换时也校验未改变的 drawable rect。

Guide 拖建在视图层处理左键及双击，独立于当前工具/光栅可编辑性。Begin 仅 arm，首个 delivered move（包括同点 move）才 append unit0/actual DPI/marker0；view flag 为 false 才 reveal，因此保留 gate0/view1 的原版隐藏例外。Release 按 raw 垂直/水平轴严格边界检查，不重新采样末点；无 move 无记录/历史，越界删除临时线但保留 reveal。原版 band classifier 不负责准入，未被控件消费的 corner/其他 drawable 外位置保持默认 horizontal。Esc、捕获/焦点丢失、视图变化/销毁/rebind 时清理仍由该会话拥有的临时记录，是明确的安全扩展，保留无关新编辑。预览通知后立即重验 owner/generation，避免重绑后遗留旧事务；Guide 使用 device-space 端点，极大正交 pan 也贯穿 drawable。

前三色使用独立 `PaintManRebuild/IncludeFillColors` 配置；原 `CustomColor3..5`、启用位和 Bucket/Close 分组的既有存储语义保持。此处验证的是重建版 QSettings 往返，不能视为原版 `pref.pff` 字节兼容验收。SpreadFill 不新增吞色线参数。

SLOB 对象工具现可通过 Y/RAC 与面板进入，按 shared Guide gate 命中（per-view hidden 不阻止编辑）。命中 marker 置 1 并显示不透明红色；绝对坐标移动，按 drawable 半开边界和严格轴向跨度决定 Modified、Removed 或保留 live Length 而不提交。pending snapshot 包含所有非零 marker，保留原版 history/dirty 规则。安全取消保留较新的 artwork 和外部 marker；held key-down/key-up 全部消耗，空闲 Delete 仍是清除光栅选区。GuideColor 可配置与重启恢复，显示 16 位通道高字节，未改变的色块保留 64 位原值。SLOB 与 LYMV 的公共 pointer pump 在 release 前补发最终 move，独立 ruler-create 路径仍只用最后一次已递送 move。

EDIT_SNAP_GUIDE/GRID 已接每视图独立开关，fresh/duplicate 默认关闭；隐藏或关闭 support 只抑制候选，不清 request。内核保留 typed Length、Guide 优先/每轴 tie、Grid phase 与 spacing 密度调整、zoom 半径以及原版整数 client 往返。PNCL/BRSH/ABRS/ERAS 首点命中才锁存后续重试；LINE/SHAP/SLRC 各阶段独立重试，Shift 跳过后续吸附，release 使用最终输入点。SLOB/LYMV/ruler-create/填充及滤镜范围不消费该 adapter。原版全笔划采样器、混合 DPI、完整 angle/ratio 约束、其余消费者、旋转/flip Canvas 与 Windows/native capture 仍未闭合。

LVOL 的同 DPI 32/64 位内核按固定 ASM 闭合 Add/Sub 半径、tile-Y/tile-X 顺序、32 位整块共享/缺失删除与 64 位逐像素白色物化、奇数轮 copyback 和不清空的交替缓冲。Sub 纵后横清除可跨缺失图块物化，最终 absent getter 为透明黑；mask 与独立矩形选区仅约束写回。PenType1 使用相交后的工作矩形；PenType0/2/3 保留原工作 bbox，多点 bbox 为完整顶点 max+1，因此空合并 mask 仍可能产生原版 performed/history。异常与取消前准备整组副本，成功后一次发布；这是重建版原子性扩展，不表示原版 OOM 时序一致。

光栅线宽操作接受不超过 4096 像素的半径，按实际平面与半径累计计算量。自由笔和多点范围的扫描按坐标和存储表示范围检查，多点保留逐行 binary64 递推。矩形不预先填满 mask，独立选区门控放到预算检查之后；极端 Rect 端点按 int64 裁剪，避免有符号溢出。以上是明确的重建资源上限，超限报错且不发布像素/历史，不以半径静默钳位改变已接内核的奇偶/隐藏 RGB 语义。

JINT 的参数时序与 LVOL 分开：`sub_57EF30` 在 begin 按当时单位和 DPI 物化 Gap/Width/Smooth/Gather，`sub_5822C0` 只读冻结 runtime。自由笔与多点范围始终 gate p/q；普通无选区矩形允许 q 在 inflate1 外环，有选区时先缩工作范围再 gate 真正相交 mask。Gap 控制搜索步数，Width 只控制 DrawSegment2；像素 RGBA 来自 live source p，alpha0 时回退到 q。native raster only-transparent 写回使用 endpoint AABB，已确认存在无像素变化但产生历史的 width0 路径。新增 core helper 复用现有 FillPolygon(flag1) 的逐行 binary64 递推，未替换为圆笔或 QPainter 多边形。

当前接入允许 exact `11110002` 主线 sibling 按原 raw 深度语义贡献 snapshot：1bit set、2bit仅3、8/16bit首byte非0、32/64bit非透明非纯白；它与独立端点mask的 Get1BitColor 门控不同。保留 COW 分组发布和取消/错误原子性扩展，尺寸/半径及总工作预算先验或在计算中检查，超限不发布目标。原版异常部分修改与 OOM 细节不作一致承诺。

选区基础将 `RegionSelection` 与 `RegionSelectionEdit` 放在文档运行时，独立于 CEL 层和平面的选择标记。不可变 mask 快照支持共享视图和历史；SLRC 的 Esc/异常只丢弃本视图预览，新选区 generation 可使旧手势失效，即使新旧 bbox 相同。Select All 每次均录历史；Deselect 只在活动选区时可用，尚未建模原版 pending-floating 缓存位。恢复文件重建选区服务，暂存光栅结果发布则采用最新选区。

直接 mask 普通分支保留原版 stateful fallback：Replace/Add 保留 request/union bbox，即使内部没有活动位；Subtract/Intersect 收紧 extent，空结果清空 state/bounds/point；FullPlane 相减先物化全选，Cleared/FullPlane 求交转 Replace。SLLA 支持非零页原点和独立的选区载体尺寸，检查坐标及像素存储能否表示。Polygon HalfOpen 对应 FillPolygon(flag0)，既有滤镜默认 Inclusive/flag1 不变。候选和 history allocation 成功后才发布是重建原子性扩展，不声称与原版先入历史再申请/应用的失败时序一致。新增公共 C++ 类型、几何头抽取和参数改变二进制 ABI，使用者需要重新构建；文件格式不变。

`Document::invert_region_selection` 提供选区反转核心：页面映射到载体坐标后翻转、先Optimize再清旧边界strip，保留页外stray bits与partial present-zero块；state4清指示缓存。活动选区准入独立于画稿目标，浮动结算与选区变化合为单步历史，纯选区编辑保留CEL与普通dirty。生产菜单已接，范围见工作流合同；见[Selection Invert Contract](selection-invert-contract.md)及[中文镜像](zh/selection-invert-contract.zh.md)。

SELECT_SELECT_TO_LAYER核心/CLI有界缺口已闭合：canonical1bit carrier按物理bits/presence导出10008000单child层，保留bounds外位、fresh零padding、实际DPI/XY，追加末尾并以单AddLayer保留选区/浮动和较新selection回放，原子准备/取消/预算已验证，见[合同](selection-layer-bridge-contract.md)；命令不解析当前画稿target、不结算floating；Lazy FullPlane仅认证origin0/page bounds，已有bitmap始终优先CopyAll。Canonical保存另沿Optimize，生产菜单及反向layer→selection已接共享工作流，中文见[镜像](zh/selection-layer-bridge-contract.zh.md)。

SELECT_COLOR四分支统一命令核心有界缺口已闭合：Document统一query/execute按native入口与结算后门控分派raster、vector bitmap及primitive，显式区分Preserve/ClearOnly/Refresh/Direct，保留history-only及primitive无尾刷新/非exact marks回放，local/targeted raster结算按typed目标scope保留无关标记与sibling像素，foreign topology沿AddLayer对象历史，见[合同](selection-color-command-contract.md)；local vector-owned结算及Command/tool捕获已按工作流合同接入。

选择与常驻 typed 剪贴板已接生产 Document/QAction：COPY/CUT、LAYP context与偏好、同文档来源identity写回、外来完整owner克隆、ConvertPaste、反选/扩缩/四种颜色选区、选区层双向桥接及SADL/SDEL；local vector/targeted结算与typed内容回放按native顺序维护Doc+284。七深raster、PaintMono投影/三pass/负坐标、Text显式字体frame与helper、原子失败和单组拓扑历史见[工作流合同](selection-clipboard-workflow-contract.md)。原版不安全Vanish空壳安全拒绝有效payload；loaded operability、字体/平台/runtime边界保留。

GAP-W03／GAP-V02 开发关闭：`PaintMan`、`paintman_process` 构建及 32/32 定向 CTest 通过。范围、复现命令、Clear 空 damage 的有界历史修复与独立平台/runtime 验收见[工作流合同](selection-clipboard-workflow-contract.md#focused-validation)。

PaintMono COPY覆盖七深primary、实际DPI投影、低深三pass和负坐标cursor；偏好与常驻写回见[工作流合同](selection-clipboard-workflow-contract.md)及[Paint COPY合同](selection-copy-paint-contract.md)。

SELECT_LAYER_TO_SELECT核心有界缺口已闭合：当前10008000单child二值源在浮动结算前绑定identity，结算后以child0实际extent按Copy1写live carrier，沿live WH/DPI及原版扩容/原坐标和partial terminal块规则，含空源/state3裁空及单步选区/floating历史，原子准备与失败保留已验证，见[合同](layer-selection-bridge-contract.md)；核心与生产UI使用相同入口；source非1bit/specialty/header脱节/非零physical padding仍在证书外，菜单见工作流合同。

`Document::morph_region_selection` 提供独立Expand/Shrink核心。按页面映射工作矩形，空交集保留原扩边工作区；先纵向后横向执行区内窗口OR/AND，收缩边界不补零。两遍保留原版transition游标产生的present-zero块，Expand保留工作bounds、Shrink扫描完整carrier extent。显式半径允许零，毫米换算显式读取载体DPI；停止或失败不发布候选，浮动结算与选区编辑为一步历史。距离对话框持久化及生产菜单已接入；见[Selection Morphology Contract](selection-morphology-contract.md)及[中文镜像](zh/selection-morphology-contract.zh.md)。

`PasteSelection::Content` 从规范化且已确定目标kind的浮动helper生成真实mask：kind1/3取主helper非零byte alpha，kind2取Paint/Line两helper非透明非白像素并集。载体尺寸和vector flags保留，原点与indication重置，访问的空块不Optimize。空结果仍记录选区历史，但不创建新floater或调用其validator；已有浮动结算合为一步Undo/Redo。普通helper分配先于像素跳过，PaintMono按raw坐标复制且不按child DPI缩放。菜单和偏好另行集成；静态与现代adapter边界见[Paste Content Selection Contract](paste-content-selection-contract.md)及[中文镜像](zh/paste-content-selection-contract.zh.md)。

共享 mask 消费按各内核的 reachability、写回与 IncludeFill 规则处理。完整目标族和 DPI 范围见[GAP-T05工具合同](gap-t05-tool-contract.md)，选择与剪贴板范围见[选择工具合同](selection-tool-contract.md)。

`Document::select_raster_color` 提供 Color/NotColor/ColorAdd/ColorSpace 光栅核心，按原版逐深度精确比较、缺块分支、mode4灰度和mode5白色分类扫描整页，不使用Wand连通性或DPI重采样。ColorSpace保留Float32归一化、binary64 YIQ与严格阈值；低位深no-op仍记历史。Copy1部分宽度分支保留末行NextY物化的空块。浮动结算和选区历史在私有Document中完成，最后校验generation并交换发布；矢量位图分支见下文，对象标记和UI集成分别处理。见[Raster Color Selection Contract](raster-color-selection-contract.md)及[中文镜像](zh/raster-color-selection-contract.zh.md)。

`Document::select_vector_color_bitmap` 提供当前Pure/Vert-Line/Face的显式位图核心：按原始Color64比较，ColorSpace读取原始渐变stop或纹理Get32像素；每对象先投影保存bbox，再用固定raw16几何写入共享页面临时位图。Replace归零原点并保留载体，Add保留旧原点，异尺寸Copy/OR保持storedbounds和游标空块；全局最小宽度由调用方显式传入。候选与浮动/选择历史原子发布。独立选区发布及未配对选区重放按当前偏好刷新全局标记；primitive颜色命令发布和浮动/typed内容历史仍独立开放；见[Vector Color Bitmap Selection Contract](vector-color-bitmap-selection-contract.md)及[中文镜像](zh/vector-color-bitmap-selection-contract.zh.md)。

选区载体DPI独立保存；仅选区与浮动历史在同尺寸回放时保留live DPI，重建尺寸时使用保存DPI，空选区保留live载体，state4重放为Mask且丢缓存，矢量选择偏好采用当前值；paired raster保持精确快照策略。Transform/Brush在准备时校验DPI变化。独立选区发布、未配对选区Undo/Redo及浮动位移回放还会使用结果载体DPI刷新全局标记，Tool捕获已按实时标记先转移再绑定源历史、最后尾刷，Paint源typed回放已接；Command捕获准入、结算与其他typed内容历史顺序独立跟踪。见[Selection Carrier Contract](selection-carrier-contract.md)及[中文镜像](zh/selection-carrier-contract.zh.md)。

`prepare_vector_color_primitive_selection` 提供矢量颜色对象标记核心：LC命中标记全部MC成员、Face只标自身，Replace门控清旧指示并清选区、Add精确保留选区；当前plane汇总覆写、owner按全部子汇总聚合，零命中仍置Doc+284。颜色/材质谓词独立于geometry、DPI和页面scratch，clear与producer共享累计资源账本。显式prepare接口由caller负责完整Document发布和命令历史，自动分支/浮动/历史接入仍待完成。见[Vector Color Primitive Selection Contract](vector-color-primitive-selection-contract.md)及[中文镜像](zh/vector-color-primitive-selection-contract.zh.md)。

Doc+284共享worker、Command/Tool捕获、COPY/CUT尾刷、选择命令结算及VecDraw/VecPaint内容回放已接。普通finalizer无统一尾刷；选择命令在最终结果刷新；typed回放先恢复内容与单一manager baseline再刷新；Ruler/Shape按独立native行为；Clear粗略miss仍尾刷且不提升state2/3。Brush/Eraser/Fill/LINE/PLLN/Shape/Gradation首次typed发布不额外刷新，保留history-only/storage-only门控。 见[工作流合同](selection-clipboard-workflow-contract.md)。

填充使用 `RasterSelection` 保存目标局部 bounds、原 mask 的共享只读所有权和整数原点差，不为每段笔划重采样/复制整张选区。`raster_selection` 限定 source/owner/raster DPI 相同；未闭合的缩放映射直接拒绝。原点采用 owning layer，不叠加 child plane 的元数据位置。BKT 读取 state2 保存 bounds；CLFL/SPFL 的 `BackingSurface` 还原 RectFill 对物理 `[0,carrierW)×[0,carrierH)` 的裁剪后再平移。这与 SLRC 在 `[-origin,pageSize-origin)` 的页面准入裁剪不同。state1 的点命中无界，但 BKT worker 保留整页 scope；共享 CFilterTool geometry 和 SPFL 跳过 state1 清理。

矩形选区切开 CLFL 内部区域时，前置 mask 清理会暴露边界并拒绝整块；完整包含边界的对照仍可填色。SPFL 不把选区 bbox 当作 occupancy 边界，因此一像素选区也可利用外侧邻点完成修补。UI 合成事件覆盖同 bbox 新 mask 取消 held SPFL、redo 保留与新的选区不被覆盖。此处为静态契约和重建测试，不是原版运行像素 golden。

## 工作区交互

本节列出工作区的功能和验收边界；当前缺口与优先级以[缺口台账](paintman-gap-audit.md#当前缺口台账)为准。

| 要求 | 当前状态 | 操作验收 |
| --- | --- | --- |
| 画稿标签直接拖出 | **用户新增，双平台限定拖出/返回已验证；其余边界待验收** | 从画稿 tab 按下并拖离 tab strip 即可弹出为独立画稿窗口，主窗口内部松开也有效，主窗口最大化时不必拖出整窗边界；提供明确的拖离即可弹出提示；保留同一文档、像素、dirty、历史和视图状态。开启面板锁定后仍可拖出画稿；拖出后主窗口剩余 MDI 画稿继续保持标签模式最大化，不能退为未最大化子窗。 |
| 合并 dock 的顶部多标签 | **用户新增 / bug 修复，macOS 双 tab 与 Windows 合并保留 B owner 已验证；其余待验收** | 将多个面板合并为一组，顶部显示 CSP 式多个 tab；逐个点击可切换对应面板，切换和调整尺寸后其他标签仍可见、可访问，不丢失面板。 |
| 重新停靠无图像重建或灰闪 | **bug 修复，已实现并经合成验证；native 剩余待验** | 将浮动面板重新停靠到主窗口并重复浮出/停靠；画稿复用现有图像与视图内容，不因面板 redock 重新解码或无意义重建，不出现无意义灰色闪屏；像素、缩放、历史和 dirty 保持。 |
| 应用内画稿窗口层级 | **用户新增 / bug 修复，隔离 macOS native 层级/焦点/modal 已验证；跨平台待验收** | 应用内主窗口位于 detached 画稿下方；操作面板后画稿不被主窗口遮住。切换其他应用时不全局置顶、不主动偷焦点；打开保存/关闭等 modal 时对话框正常位于相关窗口之上并可操作。 |
| 锁定面板排布 | **用户新增，已实现并经合成验证；native 剩余待验** | 锁定状态重启后恢复；仍能拖分隔边调整面板尺寸、展开或收起侧栏，但不能将面板浮出、重新 dock 或换位。解锁后恢复这些布局操作；锁定只作用于面板，不限制画稿标签拖出或画稿窗口操作。 |

| 要求 | 操作验收 |
| --- | --- |
| 固定眼睛与编辑目标列 | 图层/平面树使用固定眼睛、编辑目标和名称三列；名称点击选择编辑目标，铅笔标记指示当前编辑平面；激活隐藏目标会无 dirty 自动显示，不新增历史。窄面板保留可达的眼睛列。 |
| 显式眼睛操作改变显隐 | 左键在同一眼睛单元按下/释放或显式 native AX checkbox 激活可切换该行显示，保留浮动内容并标记 dirty，但不新增历史或截断 Redo；像素 Undo/Redo 保留当前显隐。名称点击只可自动显示隐藏目标，树内 Space 不切换显隐，Canvas Space 保持。父层隐藏不覆盖子平面自身 flags。Shadow/Shadow Paint 添加“背涂参考”显示别名，原始名称字节及既有保存/显隐语义不变；普通 Color fill closure 仍不读取该独立参考层。 |
| 独立画稿拖回停靠 | detached 画稿提供客户端拖回条及“返回主窗口”按钮，拖至主窗口画稿区/标签区可返回；复用原 MDI host、Canvas、文档/历史、dirty、zoom/pan 和 Light Table model，不重新载入或 fit。Esc/失活取消拖动，关闭/模态/目标变化阻止过期的排队返回。此入口不依赖原生标题栏拖动。 |
| 被动焦点保护 | 面板获得焦点或 Qt 被动重新激活旧 MDI 页时保留 detached 画稿的命令 owner 及 Light Table model；显式画稿点击、打开、tab/键盘导航仍可切换 owner，modal 导航不误切底层文档。 |

侧栏功能与操作要求：

| 要求 | 操作验收 |
| --- | --- |
| 左右多列侧栏 | 主窗口左右均可容纳多列面板；逐列操作互不覆盖，不丢失已合并面板的顶部标签及当前面板。 |
| 每列三种状态 | 每列支持“展开 / 功能图标栏 / 双箭头细栏”；单箭头将展开列切为功能图标栏，点击功能图标时整列展开并定位对应 panel，双箭头可收为细栏并从细栏恢复；逐列往返后面板归属和选择保持；当前源码中右侧单/双箭头方向与左侧镜像。 |
| 可见宽度抓手 | 展开列提供可见、可命中的宽度抓手，拖动能调整该列宽度；收起再恢复后保持先前宽度，锁定布局时也能 resize。 |
| 面板三横菜单 | 每个面板提供三横菜单，完整列出该面板当前所有已实现操作，并按当前上下文正确启用/禁用；逐项调用与现有入口行为一致，不用无效占位项冒充功能。 |
| 全侧栏临时隐藏/恢复 | 提供独立可配置快捷键和菜单，隐藏后再触发恢复每列此前的展开/图标栏/细栏状态、宽度和活动 panel，重复操作不覆盖原状态。原 F12 保留 `WINDOW_BROWSER`；新默认使用 Ctrl+Shift+F12，macOS 为 ⌘⇧F12，macOS native ⌘⇧F12 compact 细栏已验证，Windows 200% fixture 的 Ctrl+Shift+F12 也已验证，完整冲突矩阵仍待验收。Tab 继续原 Canvas/色盘切换颜色快捷组语义，不用于隐藏侧栏；输入控件及对话框保留正常 Tab 焦点导航。 |
| 面板组纵向折叠 | 每个 group 可沿纵向折叠到仅保留标题，点击可恢复内容及先前高度；折叠不移除面板、不改变归属或画稿状态，布局锁开启时仍可操作。 |
| 总宽不足时自动收起 | 可用总宽不足时自动将列降为 Icons/Collapsed，保持画稿与控制可达；自动降级独立于用户 preferred 状态，宽度恢复后可还原先前偏好、列宽和活动 panel，不把临时降级永久保存为用户选择。 |
| 与布局锁兼容 | 布局锁开启时仍可调整宽度、逐列 collapse/expand、点击图标定位面板以及独立快捷键/菜单临时隐藏与恢复；禁止浮出、重新 dock 和换位的原约束继续生效，画稿操作不受锁定限制。 |

窗口过高问题列为**bug 修复，隔离 macOS 小窗口几何及自动图标栏已验证；Windows 200% 物理 resize 已验证，macOS 物理手势及混合缩放跨屏仍待验收**：

- 窗口尺寸、位置和可用区域统一使用 Qt 逻辑坐标，按目标屏幕 `availableGeometry` 约束外框；计入窗口装饰，保证标题栏与底栏可见可操作。macOS HiDPI 的逻辑尺寸与物理像素分开处理，Windows 显示缩放也使用逻辑尺寸；不得对已是逻辑坐标的 geometry 重复乘 DPR。
- 内容过高的 panel 在自身可用区域内滚动，不能用内容最小高度持续撑大主窗口；切换高面板、合并标签、展开侧栏和锁定布局后均保持窗口可达。
- 首次打开、恢复保存布局、屏幕断开或跨不同缩放屏幕移动时，重新按当前可用区域校正位置和大小；保留可恢复的布局/列宽状态，避免旧屏幕物理尺寸直接套入新屏幕。
- 操作验收覆盖 macOS Retina/缩放显示及 Windows 不同显示缩放：在小可用桌面打开高面板、重启 restore、往返不同缩放屏幕；确认标题栏、底栏及滚动内容始终可达，窗口不超出可用区域，也不因重复 DPR 换算异常放大。

上述操作需在实际桌面窗口中验证拖放、层级、焦点和 modal 行为；合成测试只能补充状态保持检查。布局调整不应产生画稿历史或 dirty 变化。

## 生产上色工作流

| 功能 | 当前实现 | 尚需验收或补齐 |
| --- | --- | --- |
| 自由色盘与集合 | 80 槽、八组数字键/Tab 切换、主/副色与活动槽、Alt/Option 登记、集合管理、色块编辑排序、`.scs/.cpf` 导入导出和配置持久化；色盘操作不修改 Cel 历史 | 完整原版交互与视觉布局对照；原版兼容保存限制继续与现代集合能力分开 |
| Sub Palette / 参考图 | 文件或当前画稿注册、精确像素取色、可选登记色盘、前后参考图、上一张自动载入、缩放平移及 Canvas 同步；恢复原版配置键 | 原版逐项 UI 对照和所有失败路径；源图只读，不以显示精度替代取色精度 |
| Color Chart 色指定表 | 独立 `.rcc/.ccf` 文档，10 页 × 128 项；A–E 常驻面板、查找、命名、剪贴板、颜色提取、主副槽转移、保存策略和撤销；MDI/常驻面板焦点和滤镜预览取消测试通过 | 完整原版重开及 Chart 滤镜像素对照 |
| 两 Cel 生成换色表 | 独立源/目标对话框；相同尺寸的扁平 32-bit 图逐坐标比较，源色首个目标生效、最多 255 项、按 native 无符号源色键排序；保存成功后载入批替换窗口 | 真实原版生成输出 golden；非法或未完全可渲染输入继续拒绝 |
| 颜色批量替换 | 源/目标捕获、启用、单行/全部交换，当前/全部打开/序列执行；`.src` 全精度 WBRC、`.crf` compact V2、`.ColorReplace` 别名；取消及文档级提交 | 完整通用批处理输出模式；未闭合旧规则族继续拒绝，序列失败注入仍需覆盖 |
| vector color metadata | `0x21200000` 的 RVLCurve/RVFace 有界颜色重写，保留几何和未知后缀；32-bit failed cast 继续、64-bit failed cast 停止后仍处理 metadata；metadata-only 变化进入 dirty/保存/撤销 | 非完整 vector 图验证或渲染；需要含真实活动曲线/面的原版换色 golden；补 metadata-only 历史与跨层失败回滚测试 |
| 主线/彩线与资源恢复 | ff01 主线归属和 ff06 按颜色分组 PackBits 掩码恢复；显式分离对话框及当前/序列路径已接入；标准图像底图与 shadow 资源分开写出 | 不等于完整平面转换/分离功能；ff03/ff04/ff07、ff06 mark 语义仍未知，不能破坏性覆盖 |
| Bucket / CLFL / SPFL | 两组 Bucket 预设、吞色线及参考；CLFL/SPFL O/U、自定义/禁用 RAC 键、专属 controls 和 typed provider query/execute 已接入；CLFL 全部 PenType 0–3 与独立 solver 已完成当前切片，分离 Fill 不使用普通线证据，SPFL 延迟历史已有专项验证 | 补缝距离的原版舍入/截断修正；CLFL 原版像素边缘、矢量、不同 DPI 与低位深 worker 未闭合 |
| 替换线条颜色 | 原版公共 40075 恢复正确入口；独立光栅操作按现有 tile、Alpha、32/64 位及模式 5 白色规则替换当前色；无选区/矩形/共享 mask UI、owner 原点及撤销测试通过 | 向量适配与非矩形选择工具入口；原版单独命令输出对照，组合操作样本不作为单命令像素 oracle |
| 漏涂检查与 Zoom | 检查为纯显示变换，不进入像素/历史/导出；Zoom 使用恢复的倍率、吸附、锚点、拖框与 Alt/Option 方向规则 | 原版连续操作和跨平台键盘实测；物理数位板及驱动压感单独验收 |
| 胶片/文件夹序列 | 数字自然排序、子目录选择、异步缩略图、首/前/后/末跳转、dirty 行、当前/全部保存；缺号不补帧，浏览不自动写盘 | Native CutFolder 不在此实现中；完整序列输出模式及写入失败恢复仍需验证 |
| 多视图 / MDI | 同文档共享像素/历史/dirty，独立缩放平移和 Light Table，增量同步、标签/平铺/层叠、独立桌面窗口；最后视图关闭提示和跨视图手势取消已接入 | 完整保存/关闭/退出/活动会话矩阵与 Windows 原生窗口验证 |
| Light Table | 每视图集合、载入/重载/删除、序列、变换、透明度、可见性、ViewLayers、Mono/Half 源变换和配置已接入 | SWAP 已实现同 Canvas/model/zoom、全行几何补偿及已打开 modified 目标复用，modal/state/lifetime guard 已验证；native 连续元数据坐标、旋转后 mirror；generic 未变换图像按 1:1、不加 DPI 缩放。CPU变换AABB/rawclip、SeeThrough及内部64位profile已接[核心合同](light-table-render-contract.md)；原版runtime、UI交互与libm/x87末位尚无像素parity |
| 滤镜 | 对比度、曲线、色阶、自动对比度、锐化/USM、模糊/高斯、HSV、色彩平衡、除尘后端与窗口；预览/取消、目标限制、参数保存、重复执行及 Chart 历史已接入 | 注册命令包含设置/执行/重复入口，不能计为同数量独立算法；完整设置矩阵、数值边界及原版像素 golden 尚需验证 |

`.src` codec 支持完整 u16 行数，手动新增和两图生成限 255；`.crf` 只保留颜色高字节并重载为不透明，应用偏好保留完整颜色。色替换按较早启用行优先，异常/取消不提交整个候选文档；序列逐文件保存已完成的行不因后续行失败而全局回滚。metadata parser 仅验证边界和目标记录，不承诺其他 pool、引用图或嵌入平面的完整安全验证。

活动工具的正式后续范围见 [34 项工具覆盖与开发范围](paintman-tool-coverage.md)。当前 23 个可选入口，包括 SLOB、所选 raster layer 的 LYMV，以及内核仍部分覆盖的 CLFL/SPFL、LCOL/DUST/BLUR/JINT/LVOL；其余 11 个 tag 无活动工具专用 handler。**23 个可选不等于 23 个完成**。各项只采用对应的验证范围；同名菜单或独立内核不等于活动工具完成，既定工作区优先级保持。

## 文件与文档边界

CutFolder `.mng` 管理文件已有 raw LE tag/length codec、native 首匹配字符串/十进制查询和按原偏移覆盖，`mng-write/copy/string/integer` 提供实际 headless 文件路径。`mng-write` 以显式参数写 tag0–8，整次编辑先完成私有候选再原子发布；原版变长覆盖会保留或破坏后续 framing 的行为保持可见。CF06 子目录索引已有 raw BE codec、native 显式编码投影、原版数字标签 helper 与目录刷新状态机，`cf6-write/copy/info/refresh` 提供实际文件和显式 Close 写回。独立`cf6-write`/`cf6-refresh`/`mng-catalog`已接`--pref-code-page`，UTF8参数与JSON经严格ACP桥转换，已有raw条目不重复编码，refresh先完成有界JSON准备再Close；raw copy/info保持独立。CP1252默认C-locale排序已闭合，其余NLS/locale/Shell排序仍开放，见[CF06合同](cel-folder-contract.md)及[MNG catalog合同](mng-catalog-contract.md)。MNG mode2 catalog 已接局部路径去重、角色/Shell-provider或ASCII排序、跨MNG追加；`batch-set-resolve-native` 通过显式Documents输入完成Output环境载入，并可保存规范化PFF，见[MNG Catalog Contract](mng-catalog-contract.md)及[中文镜像](zh/mng-catalog-contract.zh.md)。CT06完整raw档案已提供根元数据/三组类别/模型/铅笔笔画与全部suffix的BE读写、显式九标签默认档案和mn6-copy/info/create，见[MN6 Archive Contract](mn6-archive-contract.md)及[中文镜像](zh/mn6-archive-contract.zh.md)。[CutFolder新根owner](cut-folder-root-contract.md)及[中文镜像](zh/cut-folder-root-contract.zh.md)已接自动命名、New metadata投影/条件Length赋值、目录布局、MN6→MNG保存、只读/dirty/显式Close和cut-root-create真实CLI。[模型路径合同](cut-folder-model-path-contract.md)及[中文镜像](zh/cut-folder-model-path-contract.zh.md)提供native ASCII引用解析、显式bound path保存及mn6-model-paths/repath；[模型缩略图后端](model-thumbnail-contract.md)及[中文镜像](zh/model-thumbnail-contract.zh.md)已接 FF07/CEL-DGA key1 快速读取、RN53 fit、整数分桶取样、RLE32导出、显式原子资源写入和三条 model-thumbnail 命令；[已有根加载合同](cut-folder-root-load-contract.md)及[中文镜像](zh/cut-folder-root-load-contract.zh.md)已接 MN6 优先准入、MNG profile2、完整runtime字段投影、逐模型绑定/坏thumbnail省略、源图自动写回及cut-root-load/save/admit真实CLI；显式native/host映射支持首项优先和不可用路径。[持久子目录](cut-folder-children-contract.md)及[中文镜像](zh/cut-folder-children-contract.zh.md)已接四组mask、保留CF06 owner的复用/prune/排序、可重试Close和cut-root-children；[根引用manager](cut-folder-root-manager-contract.md)及[中文镜像](zh/cut-folder-root-manager-contract.zh.md)已接有序acquire/release、同MN6 target重复owner的首匹配、最后release发布和cut-root-cache。[编号catalog文件执行](batch-set-catalog-contract.md)及[中文镜像](zh/batch-set-catalog-contract.zh.md)已接Output0/1路由、Cut前缀回退、Divide、Source0镜像和native环境run入口；runtime Shell/alias provider仍独立开放。详见 [MNG Management Contract](management-file-contract.md)及[中文镜像](zh/management-file-contract.zh.md)、[CelFolder Contract](cel-folder-contract.md)及[中文镜像](zh/cel-folder-contract.zh.md)。

| 范围 | 已有实现 | 剩余范围 |
| --- | --- | --- |
| CCEL/CDGA | 栅格对象、稀疏 tile、历史和无损原始另存；canonical 已知 layer/plane 使用一基 ordinal，CEL 预览 1/2/4、DGA 1/2；保留未知 payload | 完整对象图、矢量/文字/材质/引用恢复、native preview 精确像素和可选 kind 8 |
| 常用栅格 | BMP/DIB、JPEG、PNG、TIFF、TGA、SGI、SOFTIMAGE PIC 支持限定读写；参数窗口含常用位深、RLE、质量及字段顺序 | 全变体/设置与原版输出；PNG 行过滤和可选 RGBA16 已接入；JPEG codec 版本差异及 PNG 原版输出 golden |
| 专用读取 | LIF RLE/zlib、SKF 双过采样 pass、PSD merged/选中 raster layer、RLA RGB/matte/Object ID | PSD effects compositor、RLA Z 文档/UI；只扩展原版可达合同或样本确认的位深与压缩变体（原版 PSD reader 本身拒绝 ZIP 压缩，不列为扩展要求）；现有子集待互通验收（GAP-F05） |
| PICT/PCT | portable v2 栅格子集、Bits/PackBits/DirectBits、identity QuickTime Animation；输出 DirectBitsRect，入口已接入 | v1、通用 vector opcode、变换/遮片 QuickTime 和其他 codec；原版 Windows 的 app-local QuickTime 加载/初始化成功，但 PICT 插件仍未出现在输出列表，尚无新 runtime 导出 golden |
| RAW/YUV | 按原版方向性仅输出；RAW64 在核心，当前文档合成输出 32-bit | 完整外部消费者和设置对照 |
| RETAS 外挂资源 | 有界 EOF 目录、ff01/ff06、缩略图；像素未变的 ff06 保留；未恢复语义阻止兼容覆写 | 未知资源、mark 语义与完整 host 资源组合 |
| SVD / 项目 | Score文件/结构/播放及CutFolder core/CLI已接；文件/曝光UI已接，见[Score工作流](score-workflow-contract.md) | SVD面效果、复杂拓扑与旧版曲线兼容；Score其余UI、音频设备执行验收、F03导出UI和Shell项目流程 |

## 后续实施与验收

实施优先级与剩余验收以[当前缺口台账](paintman-gap-audit.md#当前缺口台账)为准。功能实现、合成测试、真实文件往返、原版运行与平台/设备验收分别认定。

LCOL 光栅 PenType 0–3 使用 JINT→LVOL→LCOL 三工具循环；各目标族按独立边界验收。`Tool/LineColorTool` 默认 PenType=0、PenWidthMm=3、PenWidthPx=30、PressureOn=0、SyncViewScale=0、WholeVector=0；WholeVector 保留存储但不用于光栅操作。PenType1 的起点/预览先 floor、释放点最终 toward-zero，按 `RCRect::Pt2Rect` 生成矩形；PenType2/3 按 `sub_555FE0` 保留视图坐标点列，再由 `sub_57CDF0` 逆变换并调用 `RCVOffscreen::FillPolygon(flag=1)`。重建使用奇偶交点、逐行增量斜率、跨度两端及水平边补绘，并复用已由原 DLL 向量核验的 FP53 `rtDouble2Int`；静态 x87 扩展精度推导不覆盖该运行证据。DUST/BLUR 已接入各自操作内核，后续仍需补齐目标族、DPI、原版输出对照和 Windows 验证，不以共用瞬态 mask 冒充全部工具完成；保持 UI native 修复与剩余 feature 并行推进。

“编辑→线条修正→连接线/线宽修正”的 public `EDIT_JOINTLINE=40078` / `EDIT_LINEWIDTH=40080` 的直接读取 `Tool\\JointLineTool` / `Tool\\LineVolumeTool` record 路径；它们没有独立 native dialog 或 OK/Cancel 会话。菜单 JINT 先做 owner clip，再由 kernel inflate 1；原 rectangle state 2 与 full/cleared 0/1 均 ignore mask。菜单 LVOL 按 selection bounds 或 document/reference offscreen 映射并逐 plane clip。JINT Gather 只影响 vector，菜单 raster 忽略但 provider 字段保留；菜单 gate 不依赖当前 tool，其他 visible+marked+nonbusy sibling 仍可处理。LVOL preflight/budget/execution 均跳过 busy target；owner busy 只禁用 Tool，Menu 继续逐 plane 选择。算术 popup 的显示精度与步长分开：LVOL 小/大步为 .1/.5（pixel 1/5），JINT Gap 大步 10 ticks、连接线宽大步 5 ticks，基础范围宽度仍为 10；键入值按原 popup trunc(value*10) 后步进。菜单的 state3/4 消费真实 mask；目标族与 DPI 边界见[GAP-T05工具合同](gap-t05-tool-contract.md)。

当前两个菜单对矢量目标只有有限入口：无选区或矩形选区可达；菜单的 Mask/VectorIndicated coverage 适配要求 `plane.raster`，在矢量目标上拒绝，因此矢量 mask/state4 选区适配未接（`src/ui/main_window.cpp:166`–`:178`，GAP-V01）。`MainWindow::apply_line_edit_command` 发布 Paint Region JointLine `performed=false`、`storage_changed=true` 的合法候选，正 converter damage 记录一条 PreserveCurrent history；完整 CEL、保存重开、零 gap no-op 与 Undo/Redo 由 `tests/joint_line_storage_ui_contracts.cpp` 验证。

验收始终区分源码实现、本机合成契约、真实文件往返和原版运行/像素对照。只对实际执行过的测试及具体样本作通过声明；现代扩展不伪称原版，未解决差异不计入兼容通过。

### DUST / BLUR 实现边界

宿主 BLUR 与菜单 Gaussian 共用 host inner kernel：中心权重 255，半径 ceil 后支持范围截至 127，权重分母为 `255 + Σ trunc(510*exp)`，其中 `r2=384`；先纵后横，两遍整数除法和末端饱和值修正。越界输入保留透明白并参与中间 halo，不重复边缘、不重归一化。raw packed zero 不写临时图，mode4 保留该遍输入中心的 RGB、只卷积 coverage。普通Gaussian菜单后端按原版marked driver处理目标，mode4单独处理可见current；carrier页面按child Common DPI映射，stored bbox与mask采样保持原比例。PX半径不缩放，MM半径使用实际raster DPI；参数、类型、选区在worker开始时冻结，目标或选区漂移拒绝旧输出。RGBA最终Copy保留透明backing与32位末NextY尾块，普通和cached路径分别记录typed ROI history。采样/live视觉、native original pixel golden与Windows仍待验。

LCOL/BLUR/DUST/JINT/LVOL 的共享 `RasterSelection` 已接入。LCOL 限制逐像素重着色；BLUR/Gaussian 只限制最终输出，选区外 halo 仍可参与；Dust 完成整块连通区域和尺寸/边界判定后再裁候选，邻色统计使用裁后的 mask；LVOL 仅在最终 merge 时检查选区；JINT 只检查两端，连接中段可穿越选区外。共享 CFilterTool 的 PenType0/2/3 保留原 work bbox（2/3 为 vertex max+1），轴对齐 PenType1 在选区合并后按实际 mask extent 收紧，空 extent 不调用 worker；非矩形的空 mask 可保留 LVOL performed/history。state0/1 跳过工具 cleanup，state2 使用物理 backing。紧 extent 通过有界位字扫描获得，不复制整张选区。共享工具也保存选区 generation，同值重设或同 bbox 换 mask 都会取消旧手势，保留 redo 和最新选区。

Gaussian、EDIT_CHANGEGRAY、EDIT_JOINTLINE 与 EDIT_LINEWIDTH 菜单按 state `0` 的 page extent、state `1/2` 的 stored bounds（无 mask bits）和 state `3/4` 的真实 mask 处理。后三菜单在 state0 也保留 selection carrier origin，映射为 page+selectionOrigin−targetOwnerOrigin；Gaussian 单独将 page−targetOwnerOrigin 与活动选区相交，state0 忽略 selection origin。Gaussian 按源图实际 nearest sample 生成预览 mask，same-bbox 新 mask/generation 会阻止旧 worker 结果提交，repeat 使用当前 mask。JINT/LVOL 的 owner-local coverage 不按当前小 raster 截断，较大的 eligible sibling 仍可写；EDIT_CHANGEGRAY 在所有 state 的 mixed-DPI 下禁用。公共 C++ 可选参数改变二进制 ABI，使用方需重新构建；文件格式不变。

DUST 的 core 按 marked visible 目标执行，query 要求至少一个非busy目标，实际执行仍包含busy目标；unmarked current不自动参与。共享七深扫描线内核保留报告mask/visited、原图及邻居读取物化、typed谓词/默认色、R低位unsigned投票、WORD绿色高字节筛选及companion游标。Mixed-DPI cleanup分别计算inverse请求与正向整数cell，partial carrier之外的job仍触发空分量块Optimize；仅正分量damage设置performed，同值fill也可以有damage。Native ROI history及storage/dirty-only发布已接：正damage记typed ROI item，回放保留ROI外backing；false尾保留Undo/Redo并置plane dirty，Save清零；见[活动Dust合同](filter-dust-tool-contract.md)及[中文镜像](zh/filter-dust-tool-contract.zh.md)。

参数广播使用每个 provider 的单调 revision，防止同步取消捕获时旧调用覆盖重入设置，也避免保留 NaN 的非活动尺寸字段打断共享视图广播。Qt offscreen 的 `releaseMouse` 未发出 `UngrabMouse`；取消和广播可直接测试，但该事件中的原生同步重入探针尚未执行，不能计作通过。原生同步捕获与平台行为仍需独立验收。

### SLLA 套索与选区载体

原版静态依据：具体 SLLA `sub_562FE0` 将 CreateType 在 0–3 四态循环；共用父类的三态循环不能覆盖具体工具。七字段默认 CreateType/MoveImage/ShrinkType/ExpandOn=0、ExpandDistMm=.2、ExpandDistPx=2、Lasso=1；后三个扩张字段保留往返，不推测为当前工具执行参数。CreateType/ShrinkType/MoveImage 在开始时冻结，Lasso 在事件间实时读取。已有选区时 Shift/Alt/Shift+Alt 分别添加/删除/求交；该次初始修饰键会被锁存，避免同时变成 Shift 约束或 Alt 捕获形式切换。按下期间键盘消息按原 pointer pump 丢弃；折线释放后保留点列，Enter/双击/首点8视图像素内闭合，Esc/右键回退末点。

SLLA 临时 mask 使用选择层物理 carrier 尺寸。顶点从视图映射后扣 carrier origin，再 toward-zero 取整，bounds 为 vertex max+1，FillPolygon 使用 flag0。combine 的 page 准入与物理存储范围独立；Replace/Add 保留 request/union，Subtract/Intersect 收紧实际 extent；物化后的 Intersect 以旧 bounds 和完整输入处理。MoveImage=0 命中既有选区时立即记一次历史，开始时不扩张；移动按连续绝对映射分别取整再求差，必要时左/上按256补位、右/下按原 deficit+1 扩张。中断只结束仍拥有的选择状态，保留已录历史和最后有效位置；这是 Qt 异步会话边界，不等同原版 held pump 的运行时验收。

ShrinkType 非零筛选按不可变原始边缘选种，区分主平面逐深度相等、可选主线高字节颜色与完整深度透明判定；原版 class0 连通可跨清除位。实现使用有上限的 span frontier，支持同 DPI 32/64 raster 和等尺寸 companion；实际 Fast 读取缺块、embedded/vector、mixed-DPI、不同尺寸 companion 暂拒绝，避免用假定像素替代未闭合的原版 block 行为。候选完成后才发布及资源耗尽保持旧状态属于重建原子性扩展。纯选区保存不改变 CEL；公共 C++ 结构和签名改变二进制 ABI，使用方需要重建。


### 本地浮动内容与可撤销写回核心

`FloatingSelection` 由文档持有，内容与原始对象映射共享不可变快照；工具会话只改变 live delta。normal capture 在过滤前计数 selected layer，恰好一个时才使用 plane selection marker；不额外加入 layer busy gate。保留源尺寸、DPI、plane mode 和 owner origin，像素范围由 selection bounds + origin − layer origin 决定，忽略 child metadata origin。state1 CopyAll/DestroyAll；state2 部分物理块通过 mode1 `ClrRect` 清为默认透明白（32-bit `00FFFFFF`、64-bit `0000FFFFFFFFFFFF`），完整256块释放；state3/4 在 carrier 内按真实 mask 清理，再对请求触及的逻辑图块做 alpha Optimize。32/64 一般 Copy 的缺块分配不同，只有裁剪前精确全幅请求走 CopyAll 并保留物理尾区；mode5 WhiteToTrans 仅作用于32位 rectangle/mask。

state2 部分矩形清除不是 raw-zero。state3/4 的缺失 mask block 与 allocated-zero mask block 在浮动剪出时也都会留下透明白色 RGBA；它们经过不同的物理 backing、遍历及 Optimize 路径，不能合并成相同存储状态。下文旧说明把前者记为 raw-zero 属于错误判断；当时的 focused 计数保留为历史结果，但不验证该 raw-zero/transparent-white 区分。

普通 `sub_61D8D0` 写回先按原 source identity 找目标。已分配块的逻辑 extent（包括透明块）决定扩张；左/上按256补位，右/下精确扩张，全 raster children 共同重排，保留物理 backing 和 child metadata origin。相同 DPI 的 CommonCopy3 将高位深源经 packed32 采样；普通混合使用独立32/64算术，source mode4 将 sampled RED × alpha 写入目标 alpha 并保留 RGB，destination mode5 跳过 sampled white。`sub_6743D0` 是 CUT 到应用全局 holder 后清除，不能当成普通写回。

capture mode0、offset mode2 和 materialize mode1 与选择/像素快照组成事务。mode1 普通结束不改变选择；选择命令将选择快照与结束操作合为一次 Undo。mode2 不替换 payload。history 不保存 capture frame 或 source provenance，但 live receiver 保留 sticky provenance。完成整个候选与历史分配后才发布；分配失败保持旧画稿、选区、payload 和两条历史栈。native raster 内容历史在 Undo/Redo 后仍锁存 dirty；普通保存写回在 I/O 前独立完成，失败不回滚该完成步骤，成功保存才清 dirty。超过100条历史并淘汰原始 capture 后仍可写回/保存；不改变历史上限。ExactRaw 在写回前拒绝 pending 内容。

### 选择遮罩的图块所有权

`BinaryMask` 在逻辑位之外独立保存256×256图块存在性。置位物化块，清除最后一位仍保留块；显式 Optimize 扫描请求触及的整个逻辑块，只释放空块。复制同时保留 logical bits 与 present-zero；复制赋值使用候选，两个 vector 任一分配失败都不改变原对象。移动与共享选择历史保留两种状态，不用 any-set-bit 推断存在性。公开 C++ BinaryMask 布局改变，使用方需重新构建，文件格式不变。

Replace 先清空旧块，按 page 准入后的 A 执行同坐标1-bit Copy。只有 A 在 offscreen 裁剪前精确等于源/目标整幅才走 CopyAll；一般 Copy 对缺失完整256块保持 absent，对缺失部分块物化 present-zero。SLLA 凹多边形的 bbox 因此可保留全零块。Add 遇到 present-zero source 也物化目标，且不 Optimize；Sub 只处理 A，Intersect 只处理旧 bounds，两者仅优化触及块，并从整个 offscreen 查找新 tight extent。旧 bounds 外的活动位和未触及的全零块可以保留；全局位为空时才清空全部 backing。载体扩张按整块补位平移存在性，新槽保持 absent。

选择类型筛选成功时销毁旧 backing，再物化映射后的 tight result rectangle 触及的全部图块，包括全零内部空洞，不保留旧范围外块、不做最终 Optimize；失败保留原位与图块状态。浮动剪出规则：missing mask block 的 fast `ClrRect` 与 allocated-zero block 的 `Set1BitColor` 都使用各自默认透明白色；非256对齐 origin 下，它们可能在邻接像素旁产生相同隐藏 RGB，但仍保留各自不同的图块存在性与遍历/Optimize 语义。

### 浮动内容与普通编辑衔接

新套索在采点及退化/取消时保留浮动内容；接受手势后，以已写回的候选画稿生成 mask、执行来源验证，再把写回与新选区作为一次历史发布。固定 ASM `5636D0 → 6752B0 → 61D8D0` 证实该内容顺序；原版先入队再申请/应用候选，重建仍采用候选与历史申请成功后原子发布的扩展，不声称 OOM 时序相同。

普通绘画、SelectedLayers 移动，以及菜单修线、滤镜、平面分离、颜色替换/序列暂存操作在读取像素基线前写回待定内容。共享视图刷新后复核窗口/Canvas、内容代次、选区值及代次、当前层/平面和所有选择标记；回调切换目标、替换选区或开始新手势时，旧操作停止。纯工具切换、目标激活、Grid/Guide 和选择手势继续保留浮动。

图层/平面行眼睛经原版 `474A20` 的 dirty vslot 改显隐，保留浮动和 Redo，不新增历史。隐藏目标激活则 clean auto-reveal；同拓扑像素/浮动历史回放保留当前 flags[1]。正常保存后刷新共享视图，写盘已完成时刷新异常不再误报 I/O 失败或重复写盘；刷新中产生新的 dirty 修改仍阻止关闭。保存全部/关闭的遍历使用弱视图句柄。

### 原版光栅与浮动预览核心

新增独立 `PreviewPixel`/`PreviewImage`/`PreviewScene` 和可复用的本地 `FloatingPreview`。主缓存 RGB 是从白色累计扣除的补色，不能作为普通 straight RGBA 绘制。后向合成独立计算 coverage weight 与剩余 alpha；32/64 位保留各自 density/采样精度，mode5 在量化前判断原始白色。owner mode2 忽略源 alpha、强制满 density、缺块补不透明白；主层循环在 mode2/mode4 后停止，再决定是否还能取背景颜色。初始 density 用 rtwUtl `rtMulDiv`，25%=64、50%=127，不能误写成统一截断除法。

kind1 将捕获内容在初始页面/选框交集中 flatten，helper 再以默认 density100/mode1 位于全栈前方，半透明颜色存在原版二次补色。kind2 复制 Paint/Line 原始采样到 fresh helper，按 family 插在每个可见 PaintMono owner 的对应原 plane 前，不继承原 owner opacity；原 plane 隐藏仍可插入 helper。移动只复用 helper 并改变 delta，不按当前位置重新 flatten。局部与全量调用共用像素 kernel；预览与写回共用来源 map/双侧 raster 校验，helper 图块索引通过不可变指针共享，避免匹配层数乘以图块数的重复分配。

受限 plane view 是独立 LAYP1DC 开关；默认不能仅因当前 plane mode4 就显示灰色 mask。受限raster路径仅绘制当前层的current mode4 plane；普通Text/Indication仍逆序彩色绘制所有可见child，保留owner2/4栈停止；kind2走独立插入分支。ColorCheck 在原版主 CRender 后转换黑白，保留浮动、暂时移除 LightTable；GetFrom2 读取转换之前的 cache。Canvas 接入与准入见下文。

### 灯箱与漏涂检查的预览阶段

`render_layers` 与 `finish_background` 分开文档内容和背景，供独立视图的灯箱集合在两者之间合成。新增32位灯箱 row→set 与 set→main 像素接口：row 浓度按原 `rtMulDiv` 缩放到256；SeeThrough开启使用普通补色，关闭时替换尚未不透明的目标，Monotone/Halftone分支按原指令平方权重。已累计的set RGB进入main时不再乘源alpha。Monotone负乘积保留SAR向下取整，Halftone分别右移源色与指定色。

漏涂检查在主缓存上判断精确三原色；半透明红色形成补色cache后不一定仍为纯红。部分透明三原色保留原版两次binary64乘法与截断，alpha33→32。七类辅助层过滤保留原文档索引和kind1/kind2 helper，避免复制并删层后来源map失效。权威ASM合同及中文镜像已同步。

### Canvas 浮动预览、灯箱与取色接入

Canvas 的受支持光栅路径已改用typed preview，已有pending载荷在新建视图、全量/局部刷新、撤销恢复及文档交换时可见。浮动helper按owner、payload、frame、页面与DPI复用，位移只重建scene绑定。缓存先完整准备，再发布；局部更新在所有共享QImage副本准备成功后写入，失败保留旧视图。交换预先生成显示、检查前颜色与helper，commit仅移动/交换状态。

文档缓存保留原版补色RGB和alpha，绘制时单独转成不透明RGB，避免再次按alpha叠白。每个Canvas自己的LightTable先按row→set合成，再进入文档内容与background之间；取色使用同样的步骤。LightTableModel另外提供未映射参考raster，不改变原有已映射字段或直接参考取色。已有已映射cache可跳过重复调色，但保留Monotone/Halftone非SeeThrough的平方权重。ColorCheck保留独立检查前缓存，GetFrom2不再取得屏幕黑白色，也不会因黑白输出不透明而丢失原alpha；检查期间不读取LightTable回调。

新增`UnsupportedPreview`区分未覆盖格式与损坏存储/预算失败。无pending时保留既有低位深、BGR、不同DPI与部分恢复文档的可读显示；fallback前检查全部可读raster的图块。已有pending遇到未覆盖组合则报告失败并保留payload和旧缓存，不能悄悄显示仅有cut source的画面。公共C++结构增加字段，使用方须重新编译并链接；持久文件格式不变。

### SLLA MoveImage=1 手势与预览预检

Canvas 已接本地同 DPI 32/64 位矩形、mask 和 FullPlane 捕获。源像素剪出前准备 kind1/2 预览；位移发布前准备局部预览及 QImage 写入副本。既有浮动再次拖动只记录 offset 历史，即使 MoveImage 已关闭也不重复剪出。释放、取消和失去 grab 保留最后接受的位置；旧新紧 frame 裁剪后并集用于损伤刷新，移出页面不会按远端坐标分配大画布。

Document 回调预检比较内容/选区代数、实际选区、浮动指针以及当前层/平面、选择标记和可见性，避免同代数 runtime adoption 覆盖新状态。同步销毁、重入新手势、修改选区及抛错均有定向检查。发起视图和 Document 发布后才刷新共享视图；共享视图刷新失败不提供跨视图回滚。

### 图层／平面排序历史与浮动来源

核心新增完整 permutation 排序接口，历史只保留反向索引，不保留旧像素／属性副本。发布前准备容器、历史和浮动来源的 old→new 映射；后续 Undo/Redo 保留当时的对象属性、可见性、选择标记及当前对象。浮动 payload、capture frame、delta 与选区几何不变，来源在图层和平面排序后仍指向原始编辑对象，最终保存／写回不会落到同 family 的其他对象。

原版 OrderLayer/OrderPlane 在执行后增加文档修改计数，回放不调整该计数；重建沿用这一不对称语义，而非以保存点比较推定 dirty。完整原版 drag 是稳定移动选中组；“上移／下移”是重建扩展入口，使用完整 permutation 核心，不将两个按钮计作原版 drag 验收。其他结构操作的身份与历史规则见各自小节。

Document 新 history variant 改变 C++ 布局，使用方须重建；持久格式不变。

### 图层／平面选中组拖动排序

实际图层树已接名称区域拖动、插入线、纵向自动滚动、完整选中组稳定插入、共享视图刷新及单步 Undo/Redo。当前图层的平面选择列补齐选择框、范围扫选和 accessible toggle，保留当前平面选中且不切换编辑目标；其他图层子行的选择列保持只读，先用名称切换 owner。实际 UI 检查通过选择列建立组，再拖动图层／平面，未通过直接写 marker 代替入口。

静态原版合同：未选行按下即成为唯一 current；已选行普通点击在释放时收缩，拖动保留组选区。起始范围是 `[x-10,x+10)×[y-10,y+10)`；插入按相邻 boundary，两个 boundary 都必须不同于按下的 source；相同排列不被额外过滤。视口内空白保留上一有效候选，视口外清候选，纵向出界（含斜向）仍滚动。独立可达的公共 Order 命令仍未证实；上述为原版 view 手势链的接入。

Qt 合并树适配：按实际行高的上下半行显示插入位置，图层作为含子行的整体、平面只在同 owner 内移动；timer 每 100ms 尝试滚动 20 logical pixels。Escape／右键、grab loss／窗口失活取消属于新增的异步会话边界。冻结文档、内容／选区代数、浮动对象和编辑目标，旧拖动不能覆盖较新的选择或在其他共享视图仍有手势时排序。原版 held-pump、Cocoa／Windows 实际输入和数位板仍待验。

C++ 使用方需重新链接；持久格式不变。其余格式与源类型按独立边界验收。

UI 指针入口及滚动 timer 已捕获分配／回调异常，按存活状态取消并回报，错误回报自身抛错也不逃出 Qt。准备阶段失败不发布排序；接受后的视图刷新失败保留已接受状态，不提供跨视图回滚。

### New／Duplicate 的图层存在历史

空层 CEL 可创建首层，Undo 后 current=-1 且 clean；这是重建边界处理。

现有 New 光栅入口和 Duplicate 已使用独立 AddLayer 历史：新建插在当前 collection index+1（视觉上方），复制追加到末端（视觉最上方）。复制保留当前 live layer remainder 的完整已建模 metadata／子平面及 current plane，名称按原版 `share.sys` 16007 追加“的拷贝”，再次复制继续追加；不复制浮动 overlay、不增加 clone 的浮动来源绑定。New 提供九种已建模 family、32/64 位精度和特殊参数对话框；准入及原版证据边界见[图层与平面合同](layer-plane-workflow-contract.md)。

Undo 只移除新增对象并由历史持有其数据，按移除位置修复 current／marker；Duplicate 原 source 不是末层时，Undo 选择剩余末层而非 source。Redo 放回保留的数据／后续属性，强制显示并设为唯一 current，不重建最初的 clone。插入及反向回放在发布前重映射已有浮动来源；即使捕获历史被淘汰，浮动 payload 仍能写回原始层。

文档修改状态新增共享计数：Add 的执行／Redo 各 Push 一次，Undo bounded Pop；Order 和 Guide create/edit 执行使用同一计数，回放不调整。正常 Save 清该计数。Save→Order→Undo Order→Undo 旧 Add 最终为零，而不是错误地保留独立的 Order bool。元素可见性／浮动光栅的 dirty latch 仍独立，Add Pop 不清除这些贡献。此为已核验 doc+0x20 合同；不代表全部 pixel／element 原版计数已建模。

相关例程包括 `sub_47EE90→sub_43B110(mode2)`、`sub_47B2F0`、`sub_44AD20`、`sub_60DFE0`、`share.sys:790`，以及 Guide dirty closure。实际 UI 覆盖 New／Duplicate／重复后缀、共享预览、保存重开和独立 Undo。Property、Plane Add/Copy、Convert/Delete 等后续路径仍待接入，完整 CCEL 对象图与平台验收仍独立。Document 布局／history variant 有 C++ ABI 变化，使用方须重建；持久格式不变。

### 图层 Property／Rename 与可见性所有权

实际 `CEL_LAYER_PROPERTY` 菜单已接入名称、0–100 不透明度和不透明模式；Rename
复用安全模态路径。family 限制和 mode2 禁用数值按固定 ASM 控件合同；中文名称
用 CP936 保存，超过255字节显式拒绝。对话框接受前检查原文档／视图、generation、
编辑目标、选择、浮动 payload 和属性；取消、过期目标或同步销毁窗口不应用旧编辑。

`sub_47F280` 只分配并 enqueue 一条 Element item，按 Name ->
Percent -> Mode 反复绑定。全部字段都会应用，但一次 Undo 只恢复最后变化字段，
其他字段不是额外 Undo 步骤。Property 任意有效变化只 Push 一次共享文档计数；
回放不 Push/Pop，Save 后 Undo/Redo 仍 clean。Rename 和 Property 保留 pending
浮动图像、cut pixels、payload 和来源，不经普通像素事务提前写回。

Row-eye dirty 改由 live Layer/Plane 持有；Add -> hide -> Undo Add 后 detached
对象不贡献文档 dirty。Save 仅清 live tree，detached 数据保留自身状态；像素回放
保留最新可见性及其 dirty 所有权。此处只建模 visibility latch，完整 raster/element
计数仍不在声明范围。公开 Layer/Plane/Document C++ 布局变化，使用方须重建，持久格式不变。

英文权威合同和中文镜像同步纠正了组合 Property 的历史数量。New family、Plane New/Convert、Layer Convert 与专用 Setting 的当前范围见[图层与平面合同](layer-plane-workflow-contract.md)；其余工具／格式／生产工作流按独立台账记录。仅 headless／Qt offscreen 验证，未操作桌面、Moonlight、Windows 或 dist。

### 选中／隐藏图层组删除

公共 `CEL_LAYER_DELETE` 和 `CEL_LAYER_DELETEINVISIBLE` 已接入真实菜单，
分别按选中 marker 和隐藏状态枚举整个组；原“删除当前图层”保留为扩展。
删除历史持有原图层及位置，Undo 按原位恢复并显示，最终激活最后恢复层；
Redo 按原记录顺序逐个移除并修复 current。剩余层的属性、像素及可见性不被旧
整文档快照回滚。分配全部准备后才发布删除项并移动对象。

固定 ASM 确认删除先独立写回浮动图像，再枚举候选；浮动写回和组删除分别撤销。
仅一层时在写回前返回；零候选不加结构 token；多层全选／全隐拒绝删除，但按
原版保留一次文档 token，不新增删除历史也不截断 redo。成功删除 Push 一次，
Undo bounded Pop 一次，Redo Push 一次，与组大小无关。

英文结构合同及中文镜像同步记录 preflight、选择恢复和 dirty 的精确来源。
C++ Document 历史布局变化，使用方须重建，持久格式不变。New/Convert/Setting 的当前范围见[图层与平面合同](layer-plane-workflow-contract.md)；特殊 family
observer、原生输入和 Windows 尚未验收。

### 原始字节另存与 native dirty 分离

修复 `ExactRaw` 仅凭 `modified()==false` 就写旧 original 的风险：Property、
Add/Delete 等原版回放在 Save 后可能仍 clean，但图层属性或数量已改变。现在
`Document::can_save_exact()` 与加载／成功保存时配对的内容快照比较，菜单、核心
writer 和外部格式 writer 共用判定。恢复到同样内容后可重新原样另存，不用
不可逆的“曾修改”标记代替真实比较，也不改变原版 dirty counter。

比较覆盖 base、层／平面 metadata、可见性、未知 bytes、稀疏 tile 坐标和完整
byte 内容；double 逐 bit 比较，未改动的非有限未知 metadata 仍可原样复制。
current layer／plane、selection marker 和 runtime dirty hint 不作为内容变化。
快照由解码／加载路径建立，普通 Document(data) 构造只继承原配对，不把构造前的
修改认可为旧 original 的内容。新快照不嵌套旧快照，避免连续保存形成保留链。
快照共享已有 COW raster 存储，无需编码或渲染未知载荷；直接 tile writer 必须先
分离共享 Bytes，禁止绕过现有 COW 历史约定原地修改共享数据。此处不是类型级
不可变存储。普通像素和浮动回放保留
最近保存的 original byte 身份，不把文件原始字节随历史倒退。

保存所需快照在原子文件替换前准备，成功后与路径／original 一起 noexcept 发布；
失败保留原快照。`mark_saved` 新增预备快照参数，未提供时不授予 ExactRaw 资格。
此为重建版无损另存的安全合同，不将其称为原版公共菜单行为。C++ Document／DocumentData ABI
变化，使用方须重建；文件格式不变。

### 光栅平面 Copy 与 AddPlane 历史

公共 `CEL_PLANE_COPY` 已接入现有面板菜单，菜单和执行共用准入判断。原版
query 排除八类 owner，并保护主线／paint 平面；当前接入 `0x10000001`、
`0x11210001`、`0x11220001`、`0x11240001` 四类已建模光栅。普通单光栅 owner
本来就禁用该命令，不能仅因 worker 能复制就放开。非光栅 clone worker 仍未接入，
这些目标不表示全部 Plane Copy family 已支持。

复制当前平面的 live remainder 和已建模通用属性，追加 CP936“的拷贝”，放到
所属层平面数组末端并选中。原 `sub_60D4B0` 不复制 +0x94；四个准入 family
的新平面保留 constructor mode1，原 mode4／其他 raw mode 不携带到 clone。
光栅用独立 COW 值保存完整位深和图块，64位像素不经过 packed32 转换。

Copy 不写回 pending Floating，不复制 overlay。通用 insert_plane 和 AddPlane
历史发布前准备容器及来源索引重映射；Undo 只移走原新增对象，按移除位置修复
current_plane，Redo 放回其后续状态并选中。与 AddLayer 不同，Redo **不**强制
plane 可见。当前全局 layer 选择不被平面历史覆盖。AddPlane 执行／Redo Push，
Undo bounded Pop，共用文档计数；已建模 visibility dirty 随 live/detached 对象移动。

依据为固定 ASM 的 public query、common/raster clone、AddPlane replay；英文
结构合同和中文镜像同步记录。native +0x1c 是不入 archive 的 constructor 标志，
已建模非 opaque decoder 对象采用默认1；手工不可管理节点尚无对应模型字段。
完整 element dirty counters、非光栅 family、新建／属性／删除平面和原生输入仍待补齐。
C++ Document 历史布局有 ABI 变化，使用方须重建；持久格式不变。未操作桌面、
Moonlight、Windows 或 dist。

### 平面组删除与真正组合历史

公共 `CEL_PLANE_DELETE` 已接入菜单，并把 local 浮动写回和选中组删除合并为
一次 Undo/Redo。Undo 先恢复被删平面，再恢复浮动及写回前像素；Redo 按相反
方向执行。原版保护只检查当前 plane 的五个 exact family，不逐个限制选中 sibling；
因此 current 可删时可同时删除组中 protected／opaque 平面。未知载荷按完整
opaque record 保留，删除不要求先解析其内容。

零选中／全选在浮动 preflight 之前拒绝，保留 payload、历史和 dirty。合法删除
使用独立 DeletePlanesEdit child 持有原位置与平面；CompoundEdit 保存子历史，
执行及回放均在预备 COW Document 完整成功后一次发布，分配失败不留下半组。
删除额外增加一次文档 token，Undo bounded Pop／Redo Push；浮动写回仍保留自身
dirty 贡献。Undo 不强制显示平面，并保留后续 survivor 可见性及当前 layer。

当前 local materializer 保留 membership/order，删除在 preflight 后验证该布局。
原版改变拓扑的 fallback 需要重新解析预先捕获的对象 identity，仍未接入；特殊
family cache、完整 element counter 和原生输入也未验收。英文结构合同与中文镜像
C++ Document
历史 ABI 变化，持久格式不变。

### 平面属性入口与字段历史

`CEL_PLANE_PROPERTY` 接入已解析光栅平面的名称和固定颜色。原版 `sub_482050`
使用同一 `CCelDoItemElement` 先绑定名称、再绑定颜色，因此同时变化时 Undo
只恢复颜色，名称保留；单独改名正常恢复名称。没有浮动确定调用，核心与 UI
保留实时浮动来源和内容。较早的像素／浮动历史只回放像素，保留后来的平面
名称和颜色；属性回放不增减 document modify counter。

对话框仅在 family 带 `0x200000` 位或为 `0x40000001` 时显示颜色控件。
原色取每个 16-bit 通道高字节，确定时 RGB 乘 257、Alpha 强制 65535。
隐藏控件没有原色初始化，默认黑色；最终只有 `flags[4] != 0` 且非 generic
`0x10000001` 才写颜色。颜色变化经 helper 和外层各 Push 一次，单独名称
变化 Push 一次。支持 CP936 名称、空名禁用、255 字节边界及取消；模态期间
目标／选择／可见性／内容变化或窗口销毁时不发布旧数据。

矢量颜色传播由 eligible family 的属性 UI 提供，Adjust 类型为只读展示；
opaque 对象和完整参数编辑仍受准入限制。RGB 数值控件是当前重建 UI；原版完整选色控件仍待统一。英文平面合同和
中文镜像记录固定 ASM 依据。C++ Document ABI 改变，CEL 持久字段不变。

### 非光栅共同属性与 Adjust 类型展示

平面属性不再以存在 Raster 为必要条件。CEL 解码器已经把已知 family 的共同
属性与 specific／suffix 分开，因此非光栅平面也能使用相同的名称／颜色字段
历史，保留专用载荷原始字节。opaque 对象继续拒绝；需要矢量线颜色传播的 eligible family 经专用
Document 属性路径处理，颜色字段与持久线池一同发布。

Adjust `0x40000010` 属性面板增加只读调整类型。专用 archive 的首个 big-endian
u32 是 filter kind，非零后要求一个有界子 section；读取器只检查包装边界，
不解码或验证滤镜参数，不创建 helper／LUT。Property 标签表只给 kind 1／2／4 显示“亮度/对比度”／“水平补正”／
“色调曲线”，其他可读取 kind（含零及未知）统一“外部用(不可编辑)”。
截断显示“无法读取”。归档零／未知／截断的安全读取是重建回退，
不宣称原版 null helper 可正常打开属性。模态期间类型改变则取消
旧结果。重命名与 Undo／Redo 保留 known、unknown、suffix 和截断载荷。

opaque 共同属性解析、完整选色器和
原生双平台操作仍未闭合；表型 Adjust 渲染见[合同](adjust-render-contract.md)。共同属性及只读信息不代表非光栅绘图
已经完成。新增 API，不改变 Document 数据布局或 CEL 持久格式。

### 矢量线定向颜色 archive primitive

原版 `sub_6450D0`（固定 ASM 962397–962427）遍历当前平面的 RVLCurve list，
逐项写 `+0x30/+0x34` 完整 64-bit 颜色，再写平面共同颜色；不执行批量颜色
替换路径的 Alpha 归一化。因此新 primitive 与既有 replace rules 分开。

`vector_line_plane_references` 解析 pure line `0x21110001/0x21120001`、
vertex-line `0x21210001/0x21220001`、ruler `0x40000001` 的索引包装，检查
局部 count、长度、非负／唯一引用，保留顺序；不修改 topology、ruler 或任何
suffix。`set_vector_line_pool_color` 接受独立 RVLCurve pool body、high-water
和目标索引，验证全部 pool entry 边界、索引唯一／范围、record 长度以及目标
liveness，随后固定宽度写回。所有分配和校验均在首次写入前完成。

该 primitive 原样保留未目标记录、成员／selector、scale 原始浮点位、bounds、
记录顺序及 suffix；无任何 alpha 扩展或归一化。共享的 RVLCurve 色值偏移
解析器也供现有批量换色使用，其原有 Alpha 强制不透明语义保持不变。

尚未连接 owner layer wrapper／全局 RVMCurve 图、跨平面独占引用验证与
Document Property 历史。它们是接入 UI 的必要下一步，矢量平面属性仍禁用；
没有把底层字节编辑当作完整矢量功能完成。新增 API，不改持久格式。

### 矢量所属层包装与定向发布

`set_vector_layer_line_colors` 把独立 RVLCurve pool primitive
连接到已解析 Layer.specific。支持 line／temp 三种、ruler、paint／select
两种以及 shape，共七种 owner family。解码器已经剥掉最外 specific 长度：
line／temp／ruler 直接从 base high-water 开始，face 派生类型仍先读取 nested
vector_core；后者还保留无 family tag 的完整 embedded BorderPlane section。

locator 按原版 header-first 顺序跨过 base／face／ruler／shape header 和
body，定位第六个 base body child 及第六个 high-water。验证其他必需包装
边界后复制线池，调用原子定向颜色函数，成功才固定宽度复制回原 owner。
任何分配、目标错误或后续 sibling／border 截断均保留整个 Layer.specific。
记录及包装长度不变，因此所有非目标字节、嵌套 suffix、embedded border
和 owner 共同属性都不受影响。

仅验证包装边界和线池 record，不验证其他池的语义或 embedded border 的
common／geometry 内容；测试中的 border common 也是明确的 framing fixture。
eligible family 的属性 UI 通过 `Document::set_plane_properties` 接入历史与颜色传播；
该 primitive 的包装边界检查不等于完整矢量图验证或渲染。持久格式不变。
