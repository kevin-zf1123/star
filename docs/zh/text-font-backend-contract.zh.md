# Core Text 字体后端

英文权威合同见 [Core Text font backend](../text-font-backend-contract.md)。`retas::TextFontBackend::prepare` 为普通core合成及PreviewScene准备派生文字像素；`prepare_image`另支持mixed child DPI的image/CEL缩略图几何，公开头文件不含 Qt 类型。CLI 需要显式选择：

```sh
paintman_process input.cel text.png render --text-font-backend qt
paintman_process input.cel text16.png render --png16 --text-font-backend qt
```

选项为 `render` 选择image准备，为 `raster-export` 选择[独立Text mask terminal](raster-export-contract.zh.md)，为 `layer-convert` 选择[普通Text图层转换](layer-plane-workflow-contract.zh.md)，为 `motion-check` 选择[CEL MotionCheck](sequence-playback-contract.zh.md)；未知值和重复值在替换输出前失败。默认不生成字体。被保留的源文字参数不变且仍可编辑；Layer Convert可按keep-source策略删除可编辑来源。缓存不持久化；保存可从已准备图像重建普通 preview resource。

## 准入、缓存与所有权

普通`prepare`显示profile支持非 opaque 的 Text `0x40000800`、Indication `0x48040800` owner 中 `0x40000004` child。Child DPI必须等于document DPI，后者为1..9600；owner DPI必须有限且为正，但不定义Text字号、坐标或裁剪；Owner浓度必须0..100，child无raster carrier；child浓度、opacity mode、固定颜色及owner opacity mode不改变Text字形terminal，普通显示处理见下文。其他 profile 明确拒绝；隐藏文字也准备缓存。Carrier 宽高不裁剪字形，实测缓存带局部原点，普通合成与 preview 在页面裁剪前叠加该原点；准备及后续准入都检查 owner 平移后的 signed32 坐标。

调用期间要求稳定、独占借用的文档；不得经重入修改同源或销毁 application。`prepare(data,stop)` 完成所有候选后统一发布指针，格式、参数、取消、分配和资源失败保留全部旧指针。匹配完整 specific、源尺寸及 DPI；Child/document DPI或owner属性离开profile后，普通consumer不再接收缓存；仅将owner DPI改为另一有限正值仍可复用缓存。

Backend 必须在 application 主线程创建、使用及销毁。多个实例共享自有 offscreen `QGuiApplication`，或借用调用方保持存活的既有 GUI application。普通 `QCoreApplication` 明确拒绝。macOS/Linux 独立首调用先核 OS 主线程；其他 host 需要已初始化的 Qt 主线程。本后端不创建 widget、窗口、event loop 或打印机。

`PAINTMAN_TEXT_FONT_BACKEND` 默认开启，找到 Qt6.9 Gui 即可启用，不依赖 desktop UI。运行环境需要动态 offscreen plugin 与字体。开发构建加入配置 Qt prefix 的插件路径，并在创建 application 前检查 offscreen plugin。`text_font_backend_available()` 只报告构建能力；关闭或不可用的构建通过 constructor 受控失败。

Qt 字体适配器当前支持 1 至 4,096 磅、1 至 8,192 像素的字号，局部坐标绝对值至多 1,000,000。这些范围只描述当前适配器。它检查光栅和两张遮罩的实测尺寸及补齐后的像素总数。准备时核算载荷、分行缓冲区、候选存储、字体临时空间、QImage 和最终遮罩。原生字符串保留 16 位长度。计数不覆盖 Qt 字体数据库或整个进程。

## 静态几何与现代字体适配

原版 `640410 → 7437C0` 将 DPI 截整数，再经 `RCLength(size,5)` 和 `rtDouble2Int` 换算字号；精确半值向零。本后端使用该换算，不施加 bold/italic/vertical override。Qt 选择安装字体及 fallback 字形，关闭抗锯齿后将 coverage 约为二值 mask，以 COLORREF 低 R/G/B 字节着色，高字节不作 alpha。Qt metrics、fallback 与线段像素属于现代适配结果，不是原版 GDI golden。

两个 wire 字符串先按原版 `RCArchive::ReadString` 在补零 backing 上变换：在当前 NUL 前遇 CR 时测试 `i+2`，非零才把 `strlen(i+1)` 字节右移一位，不搬 NUL；随后总把 `i+1` 写为 LF。因此 `A\rB` 变 `A\r\n`，`A\rBC` 变 `A\r\nBC`，尾部已有的 `A\r\n` 不变，`A\r\0B` 则暴露保留 B。变换后的 C 字符串经明确的现代 CP936 adapter 解码，消费到无效编码会拒绝全部候选；raw payload/suffix 不变。

显示 parser 仅按 LF 分行，每段去掉一个末尾 CR，保留最后空段。空段按空格行高计数、不增宽；总宽为逐行 advance 最大值，总高为行高累加，不 wrap。实测宽高为零时先改为一再布局字形/指示线，包括仅由空行构成的非空文本。空显示文本抑制指示线。线开启时，端点位于正文锚点右侧则文字向左展开，否则向右；连接点为 `(textX,textY+height-1)`。指示线包含端点至连接点及正文底部下划线。它裁到正文矩形与非空端点 min/max 矩形的 union，不扩端点；不透明交叠处字形优先。

静态权威为 PaintMan6.6.0.0 的 `640470/6415F0/6418F0/641A90/641CE0/7437C0`，以及 rcwCmn 导出 ASM20334–20373 的 ReadString。英文合同链接相邻 TEXT lifecycle、wire grammar；本次条件搬移说明细化其笼统 CR 展开摘要。

## 普通显示属性

原版 `62B450 → 641CE0 → 640770` 仅传 owner 浓度及 Text payload 的字形/指示线 COLORREF，terminal 固定 mode1。Owner浓度100时可用合并的不透明显示缓存，交叠处字形优先，不受child浓度、mode5白键、固定色或owner mode改变。修改这些被忽略的共同属性后，静态字体缓存仍有效；wire payload、carrier尺寸/DPI及有检查的owner平移仍参与准入。Mixed child DPI仍为独立profile；0..100范围内修改浓度可复用几何，合并不透明raster getter仍仅接受100。

Core整图、单像素合成及普通图像输出消费静态缓存时，不乘child浓度、不过滤白字、不应用通用Adjust RGB表。Preview同样使用透明普通source，owner mode2不会把Text边界内的空洞变成不透明纸色；外层Preview栈仍按原版在owner mode2/4后停止更低owner。普通图像合成没有这项owner-mode停止。Adjust表仍影响已准入raster并保留正常owner作用域遍历，Text terminal自身不读取这些表。

上述处理仅针对核心producer的`static_geometry`缓存。既有UI/dynamic缓存行为不变；MotionCheck忽略该显示缓存，改用下文的显式私有mask provider；LAYP plane view消费下文的普通彩色Text路径。Cache尾部新增opaque shared pointer，保留局部坐标的独立字形和指示线mask；旧UI/dynamic缓存该字段为空。部分浓度及mixed-DPI LightTable reference source使用下文独立显式profile。持久格式及UI交互不变。

静态依据为PaintMan ASM919150–919189的`62B450`逆序child遍历、956786–956809/956840–956864两次使用owner浓度和mode1的Text调用、983098–983104的view owner-mode停止及105494–105502的`440500`普通图像遍历。Text与Indication owner render槽在2918714/2917362均指向同一worker；完整Text terminal不读取child modifier、owner mode或RGB查表。

## LAYP平面显示

`PreviewOptions::plane_mode=true`仍绘制普通Text/Indication的彩色内容。所有可见普通owner的所有可见Text child按保存顺序逆序参与，不受当前owner、当前child或child opacity mode限制。Glyph再leader沿用普通view的BYTE mode1 terminal及owner浓度；绘制owner后仍按mode2/4停止更低栈。General raster owner继续走独立的active-current-mode4不透明灰色mask路径。

该consumer复用显式`prepare`或`prepare_image`准备的mask，包括下文mixed-DPI零placement adapter，不在Preview内隐式初始化字体。完整fingerprint、owner相位、bitmap/destination裁剪、不可变scene快照和累计资源准入继续有效。私有raster-mask adapter仍拒绝Text cache，LAYP不会将普通Text交给该adapter；浮动物化和其他owner族保持独立。

静态依据为PaintMan ASM143726–143729的`4574C0 → 651080`、983033–983104的可见owner render及栈停止、919150–919189的`62B450`逆序child遍历、956625–956719/956785–956864的`641CE0`可见性/空字符串、placement及彩色glyph→leader。配对PE的Text `9E4DAC+A8`及Indication `9E3BE4+A8`均指向`62B450`，TextPlane `9E59D4+6C`指向`641CE0`，`+68`为设置worker；这些worker中没有独立的LAYP灰度Text terminal。

## Owner部分浓度

普通准备在不透明合并丢失指示线交叠信息前保留两张二值mask。每个可见saved child直接向共同目标先画glyph，再画leader，固定mode1，仅使用COLORREF RGB及owner浓度。目标最大值`M`为255或65535，source alpha独立计算`rtMulDiv(M,density,100)`；50%分别为127和32767。Source alpha0或目标已不透明时保留全部通道；满alpha源遇零alpha目标直接复制RGB。其他情形使用`w=floor(sa*(M-da)/M)`、`A=M-floor((M-sa)*(M-da)/M)`，每通道为`max(0,dc-floor((M-sc)*w/M))`，保留两次除法。先合并mask或缩放合并cache会改变舍入及交叠颜色。

原生整篇image路径在已准入General/Line/Adjust图中消费这些cache，逆序遍历owner和child，统计可见owner及全部saved children，包括隐藏或空child，并复用根级normalization/background finish。Text本身忽略root copy flag，但单可见owner、单saved child、无背景仍跳过最后归一化：RGB17/34/51的50%字形得到raw `(137,145,154,127)`，WORD为`(34953,37137,39322,32767)`；新增隐藏child或可见零child Text owner后，归一化为`(18,34,52,127)`或`(4370,8738,13108,32767)`。这些是静态算术字面量，不是原版runtime golden；显式64位仍为target-format扩展。

Core整图及单像素合成在静态Text owner为部分浓度时选择该整篇terminal；超出准入owner的混合graph判不完整并抛异常，不回退merged straight-RGBA合成。单像素兼容路由目前渲染有界整图，批量取样应保留composite或使用PreviewScene。普通Preview持有不可变mask、平移和浓度，原位执行两次BYTE pass，保留自身owner2/4停止，不执行image根归一化。准备、image准入和Preview累计计费mask及两次访问；image根预计目标backing，Preview结果报告保留source存储及工作量。有效owner平移、DPI和浓度后改均可复用cache几何。

静态依据为PaintMan ASM954610–954955的BYTE/WORD算术、956779–956870的glyph→leader、104591–104607的透明白目标、104788–104824/105045–105068的owner和saved-child计数、105569–105809的copy/归一化及105859–106098的背景处理；普通view停止仍见983098–983104。

## Owner DPI 与 child 放置

普通Text/Indication的owner DPI可以与document不同。原版`62B450`仅使用owner浓度，Text坐标getter将raw owner origin加到局部锚点；放置使用child DPI，字体测量使用target DPI，均不使用owner DPI。Root scale1且child DPI等于document DPI时，普通image路径的正placement DPI和view/print的零sentinel均使放置比例为一。因此同一不可变字形/指示线缓存可供core合成和普通Preview消费，修改为有效owner DPI后无需重建字体。

Preview通用raster adapter通常要求owner DPI等于document；仅本producer静态Text缓存的临时carrier改用document DPI。持久owner/child元数据、raw origin、payload及history均不改变。非正或非有限owner DPI作为现代输入边界拒绝。Dynamic/UI缓存保留既有adapter准入。此规则不改变Layer Convert；后者按[独立合同](layer-plane-workflow-contract.zh.md)使用resolved source owner DPI建立目标几何。

静态依据为PaintMan ASM953656–953807/955977–956037的`640060/640120` raw坐标相加及`6415F0` child-DPI放置，以及919150–919189的`62B450`。普通view `4574C0 → 651080`在143726–143729/983031–983096到达owner render前不按owner DPI裁剪或变换；982794–982810将packet清零。普通image `440500`在104542–104551写入有效target DPI，Print `448720`在116375–116425使用清零packet。上述证据仅闭合owner DPI变化，Mixed child DPI的image和普通view放置见下文；完整print及非恒等根缩放仍需独立consumer profile。

## 普通image的mixed child DPI

`prepare_image(data,stop)`对child=document DPI保留普通profile，对其他有限正child DPI建立image-only mask。字体测量及glyph bitmap尺寸仍取目标document DPI `D`，不按child比例缩放尺寸。Image放置比例`q=D/childDPI`，两个anchor均为`trunc((owner.rawXY+localAnchor)*q)`，先做有检查的signed32相加，再binary64缩放；投影后才决定字形左右对齐。Leader使用投影union及`max(1,trunc(q))`笔宽，裁到union内，不按笔宽扩界。Root scale仍为1。

这些mask的origin为绝对坐标，terminal不再叠加owner XY。缓存绑定完整payload、源尺寸/child DPI、target DPI及owner raw XY。移动会改变投影端点分离、字形对齐和指示线形状：`q=.5`、local textX0/endpointX1在ownerX0时重合；ownerX1时投影为0/1，字形改向左。因此owner移动后缓存失效，须重新成功执行prepare_image；浓度及有限正owner DPI后改仍可复用。所有候选使用同一累计预算，最后原子发布；空Text保留合法零绘制image bundle并抑制leader。

TextRasterCache尾部新增image-geometry discriminator及源owner origin；普通merged-raster getter拒绝该discriminator。Core image/pixel即使owner浓度100也要求原生整篇路由；域外混合图或过期fingerprint明确拒绝，不遗漏文字或回退straight合成。显式Qt Layer Convert仍重建独立mode0 mask，默认provider不能消费static image/display cache。旧dynamic/UI行为不变。

原版440500为StandardImage及CEL PlainPreview/QualityPreview写正placement DPI，故这些image请求及重新生成的保存缩略图、显式CLI render共用image几何。普通view651080及print intermediate448720传零placement DPI，实际destination rect与按target DPI生成的leader bitmap几何不同；普通Preview因此构造独立零placement bitmap adapter，不使用image origins；纯Text print intermediate见下文，mixed-owner完整print路线继续独立跟踪。prepare仍要求child=document DPI；mixed普通Preview消费prepare_image准备的bitmap。MotionCheck按下文重建独立正placement mask；LAYP仍用普通零placement路径；LightTable使用下文显式profile。

静态依据为PaintMan ASM956649–956719的target-DPI生成与独立placement、955974–956095的6415F0相加/比例/截断和布局、956404–956533的641A90 leader/笔宽、104542–104551的image/thumbnail正placement、982794–982810的view零packet、116375–116407的print零packet。重建显式将ratio及坐标乘积收敛到binary64，沿用Raster Export数值策略；未核验x87控制状态下的临界行为不在声明内。语义来自静态逆向；Qt字形/线段仍为现代adapter，无原版GDI像素golden。

## 普通view的mixed child DPI

PreviewScene可从有效mixed-DPI image bitmap构造适配，不修改源cache或重新生成字体。它按raw owner加局部anchor计算6415F0(0)零placement几何，glyph W/H仍来自target-DPI bitmap；glyph移到该glyph rect原点。Leader仍为按正target/child比例及原笔宽生成的bitmap，仅移到零placement union原点，不重采样，也不加入image/view原点差作为source offset。

给定destination rect D及实际bitmap BW/BH，有效矩形为`{D.left,D.top,min(D.width,BW),min(D.height,BH)}`，随后page、请求region和tile裁剪按`pixel-D.origin`读取source。故7×6 bitmap、view union `{-3,-2,10,9}`在页面绘入`[0,4)×[0,4)`，读取source `[3,7)×[2,6)`；裁掉负destination不能重置source为零。裁剪后的Raster描述共享不可变backing，只移除新逻辑范围外的tile；cache/image origins及持久字段不变。

Scene持有独立定位描述、浓度快照和source bitmap，每child先glyph后leader走BYTE terminal，保留owner/child逆序、忽略共同modifier/Adjust及owner2/4下层停止。两次source访问和描述/backing计入同一Preview累计预算。原image cache的完整fingerprint和owner相位仍必须有效；移动会改变已生成leader bitmap，即使destination使用未缩放anchor也须重新准备。源替换后旧scene仍有效。MotionCheck绕过本adapter，使用下文的正placement mask；默认provider的mixed-DPI reference在适配前拒绝；显式LightTable字体使用下文正placement源。浮动适配器在普通view适配前拒绝mixed-DPI `image_geometry` Text cache；普通同DPI Text cache仍可用于剪贴板流程。Mixed-DPI image Text浮动helper明确拒绝，普通view完成不构成独立浮动物化consumer的准入。

Blit静态依据为PaintMan ASM956708–956864的零placement矩形/交集/source offset，以及954653–954701/954957–954969的bitmap边界、bottom-up存储和top-down逻辑遍历。Native print共享Text零placement blit；其纯Text intermediate见下文，mixed-owner完整打印和设备路线继续独立，无打印机或UI交互验证。

## CEL MotionCheck Text

`MotionFrameRequest::text_fonts=MotionTextFonts::Qt`为prepare_motion_check_frame及MotionCheckSession惰性帧启用普通Text/Indication。默认None拒绝可见非空Text，即使外部已有显示cache。生产命令支持`motion-check --text-font-backend qt`；未知或重复provider在输出发布前失败。此选择不增加PFF字段，Score播放仍为独立消费者。

Motion先按owner/child可见性和OnlyLine过滤，再decode或初始化字体；runtime空字符串在字体/owner访问前抑制两张mask。可见非空Text即使density0或完全离页仍验证字体。既有整帧空交集策略直接填BG，不准备source。字体继续要求主线程和QGuiApplication；QCore-only仅在实际需要字体时失败。

Mask按raw payload私有重建，target为document DPI，使用上文正placement比例及绝对origin，支持mixed child DPI和raw owner相位；不消费或替换调用方runtime_text_cache。Glyph→leader直接写共同BYTE补色cache，使用owner density0..100，忽略child浓度/mode/固定色、owner mode及Adjust RGB。Motion不停在owner2/4；显式BG阻止image根single-child copy/归一化，隐藏第二child不改变结果。先向raw cache插入LightTable，再整数shift结算BG，最后按物理tile减采样；播放Scale不改变字体DPI或放置。

Session冻结含未保存内容的raw Text，并清除派生Text cache引用，包括嵌套original-content快照。其他帧首次请求时私有准备，只有完整不透明帧进入cache。字体、decode、取消或准入失败使tick失效，不发布帧或保存偏好。字体payload、scratch估算、mask及两次render访问与retained/result/source/helper共同核算存储和工作量。遮罩按补齐后的像素数累计。Qt私有运行分配不在该保守账本内。

静态依据为PaintMan ASM1082768–1082826/1084376–1084417的CEL Motion请求、104542–104557正DPI包、105132–105221 OnlyLine、105371–105387 production Paint例外、956625–956757 child/empty早返及先生成bitmap再求交、956779–956870 glyph/leader terminal、105063–105068/105570–105575显式BG阻止copy/归一化、105837–106098 LightTable再BG，以及后续68C6D0减采样。Qt coverage仍为现代adapter，无原版GDI像素golden。

Motion Text扩展在macOS arm64通过9049项CPU/真实CLI检查及十项受影响suite：既有Text view/image/density/font/unavailable、Preview、Batch driver/CLI与Score Motion。覆盖两owner、mixed DPI、浓度0/1/50/100、BG/LightTable、owner2/4、Adjust、负坐标/子区、字体后Scale50、隐藏/空Text/按需初始化、资源边界、失败、raw/cache快照隔离及真实双帧PNG。公开MotionFrameRequest/PreviewOptions布局变化要求consumer重编。命令见英文合同；未执行原版、Windows、UI交互、打印机、真笔或鼠标验证。

## 纯Text CEL打印图像

cel_text_print.hpp中的`render_cel_text_print_image(data, CelPrintTextFonts::Qt, stop)`提供不含Qt类型的公开CPU接口，准入非opaque普通Text/Indication owner及exact Text child（无raster carrier），另允许混合canonical1/2/8/16/24/32/64位General `0x10000100` owner／`0x10000001` raster child的原生depth/DPI分派，返回document尺寸/DPI的不透明32位白纸图。General-only及准入Line/Temp/Paint/Select/Ruler/Shape/Frame-only图可用None且不初始化字体；隐藏child仍参与graph准入。其他owner/child域返回nullopt；准入数据的格式、取消和资源失败抛异常。默认None拒绝参与的非空Text；隐藏child及runtime空字符串无需字体。Content owner可见性被明确忽略，因此隐藏Text owner的可见非空child仍需字体；Frame保留自身owner/child可见性门控。源数据、外部runtime cache及history不变。

原版打印收集所有owner，content intermediate逆序访问owner和child，Frame另作正序后置pass，保留child可见性；owner mode2/4不停栈。没有production visibility/density强制、root single-child计数/copy、image归一化或背景family扫描。每个非空Text child私有生成target document DPI的正image几何字形/指示线bitmap，再通过独立零placement几何移位并裁剪descriptor；先glyph后leader，使用owner density0..100及BYTE补色terminal。Child浓度/mode/固定色及Adjust RGB不进入Text terminal。

旧overload默认选择CelPrintPlaneMode::Color，采用普通General LAYP-off profile，不读取全局palette状态；下文显式[LayerPalette会话](#general-layp打印会话)选择独立General alpha灰度终端。Owner/child保留上述逆序和可见性规则。放置只读raw owner XY，忽略owner尺寸、typed position及child XY；owner DPI可为任意有限正值，child Common和live Raster的W/H/depth/DPI必须一致，color order为24以下0、24为4、32/64为3，child DPI有限且为正。隐藏child的坏metadata/backing同样抛异常；有效但无原生leaf的depth/DPI组合准入后跳过，不转resampler或legacy Preview。

同DPI target32下，General owner mode2强制100%并对缺块填白，但present样本仍走各depth的leaf；其他owner mode采用owner浓度，child浓度不参与。

| 源深度 | 同DPI present样本 | 其他DPI |
|---|---|---|
| 1 | 二值mask、owner浓度和可选固定RGB | 仅2/4/8倍物理bit单元采样 |
| 8 | BYTE mask，coverage为`m*(D+1)>>8` | 跳过 |
| 24 | Packed BGR及后一个物理byte coverage | 跳过 |
| 32/64 | 既有typed RGBA；owner2 opaque优先于child5白键 | 跳过 |
| 2/16 | 原生switch默认跳过 | 跳过 |

同DPI1/8即使owner2，present块中的clear bit/mask0仍跳过，仅absent块填白。固定标志非零时RGB取保存的每WORD高byte，否则黑色；材质alpha和child mode（含白键）均不影响mask leaf。Target32的RGBA fixed color仍不参与。

1位2/4/8倍DPI按每S×S物理bit单元计数N，先算`q=floor(255*N/(S*S))`，coverage为`q*(K+1)>>8`。`D=rtMulDiv(255,ownerDensity,100)`；2/4倍启用固定色时`K=D|fixedAlphaHighByte`，8倍仅用D、忽略保存alpha。Scaled owner2不强制100%、不填缺块。2倍输出`ceil(w/2)×floor(h/2)`，4/8倍两轴floor；2倍奇数宽读取已拥有的物理padding bit，末尾奇数行及4/8不完整右侧cell丢弃，owner rawXY不缩放。Scaled非bitmap、上采样、3/16倍及其他selector完整跳过，owner2也不填缺块。

RGB24使用同一物理tile内`next=3*(256*(y%256)+x%256)+3`的byte计算`tile[next]*(D+1)>>8`，present leaf忽略opaque/white-key selector及fixed材质。可读取同tile物理padding或下一行首byte；输出依赖的lookahead越过tile时在发布前抛异常。目标alpha0/满或density0时，现代实现因结果不依赖该byte而安全短路，不认证原版访问顺序，共享native image合同同样明确此边界。

Normal/mask/RGB24只访问present tile，同DPI owner2另访问source逻辑extent内的absent块。先与平移后page求交，再将plane/block/sample、scaled物理bit读取及2倍padding计入同一预算，不复制源backing。所有owner mode均不停后续owner。Text双mask和General直接合成到同一个32位目标，不先合并owner、不经Preview fallback。General32 `(17,34,51,128)`、owner50%最终纸面RGB为`(196,200,204)`；General64 `(11ff,22ab,3377,8080)`、50%为`(197,201,205)`；50%红Text后接蓝General alpha128为`(191,64,128)`。

General静态依据为PaintMan ASM918517–918539/918571–918605的62AEF0 LAYP门和child逆序，950927–951025的63E860可见性/target/DPI分派，947823–947855/95126–95132的raw parent点及live offscreen范围，947904–947938的mode2/child5优先级/浓度，948104–948148/948344–948421的present/absent block，以及948211–948269的typed32/64 leaf。共享算术见[原生image输出合同](../native-image-output-contract.md)，打印选择copy=false、仅在原生leaf消费时使用预绑定owner Adjust表，并执行独立纸面finish。完整General depth/DPI分派现已支持；其余owner profile、其他LAYP producer和设备继续独立跟踪。补充静态依据为948138–948269/948344–948431的depth/default/missing，973331–973668/974906–975185的同DPI mask，949074–949101/949425–949453/948666–948721的scaled材质/浓度，973780–974050/974156–974476/974594–974889的2/4/8倍cell，975207–975248/975356–975459的RGB24，以及rcwCmn25509–25531的材质高byte。

普通Line `0x22100000` 和Vert-Line `0x24400000` 另准入owner32/64及有限正owner DPI且满足既有cache context数值边界及全部exact、非opaque、非raster Vert `0x21210001/0x21220001` child。私有normal cache先按owner尺寸裁剪，消费saved profile及child可见性，depth32应用Common.color RGB，depth64保留原生source8→target64 default skip；LC材质/alpha及child尺寸、DPI、位置、浓度和mode不决定此缓存。隐藏child也先参与完整attachment/ownership验证和累计准入，再按可见性过滤。runtime_vector_cache_present=false在准入后跳过整个owner，mode2也不白填，对应原版null-cache门。

Owner32同DPI打印将已归一化Common-color cache交给General同一32位typed transfer：raw ownerXY仅一次，mode2强制opaque100%并白填缺块，其余mode使用owner浓度且不截断下层。源几何及runtime cache字段不变。两条LC alpha为0、Common红/蓝、mask127的Vert得到cache `(85,1,170,191)`，100%纸色 `(128,65,192)`、50% `(192,161,224)`（rtMulDiv(255,50,100)=127）、mode2 `(85,1,170)`。ordinary/mode4 Line后仍绘制有色General；Text、Line和General共同按owner逆序绘制。

静态448720以arg8=0调用Line62D940，读取owner+100并交cache+70→63E860→63C4A0（ASM116374–116407/923164–923218）。普通cache62D220用内部packet20/28=1、可见Vert Raster8/Common RGB，最后仅一次650B10（922575–922649/922769–922856/962240–962260）。重建沿用有界normal2私有生成，关闭可选app全局minimum-width/style上下文；原版62E820读取app设置，5E0340将零映射normal1、非零映射normal2（924816–924861/924915–924930/794551–794595），打印本身不选AA。原版live-cache freshness及runtime像素一致性未验收。Temp在62D220入口直接转下述独立LC材质62FC10。

Line wire预留、隐藏graph准备、Raster8、byte scratch、actual-depth owner缓存、外层transfer及前序Text/General目标共享同一账本。空cache准备保留既有storage/work；cost准备和render均传播取消，只返回完整私有输出。

Temp `0x20000200` 另准入owner32/64及有限正owner DPI且满足既有cache context数值边界、exact Pure `0x21110001/0x21120001` 或Vert `0x21210001/0x21220001` child，保留各alias实际引用语法。此cache按normal1消费LC几何和actual cache精度的Color64材质，逆child、逆LC，不走普通Common-mask或其末尾归一化。Child Common色、尺寸/DPI/XY及浓度不替代LC材质；source alpha0保留已有normal1像素。私有cache先按owner尺寸裁剪，同DPI时外层typed32/64→32再单次应用ownerXY/浓度或mode2 opaque100%；exact2/4/8倍DPI彩色cache沿下文scaled source-depth skip；隐藏sibling、null-cache、mode4下层和完整私有发布遵循普通Line相同规则。

原版62E820先置AA0，Temp32/64绕过设置分支，构造normal1 context（+5B4=1、逆序+630=1），62D220立即转62FC10（ASM924821–924856/924915–924930/794548–794595/922547–922558）。四Line alias均进CVectorLinePlane→6453C0，不读Pure Border或Vert peer mask（926874–926918/962828–962880；factory945677–945681/945772–945825/963829–963853）。59C2F0读LC Color64，647EB0在已有alpha下合成normal1 full span；5DD1C0/5DD2D0在normal1早返，Temp又绕650B10（675676–675690/968026–968137/789413–789416/789543–789546）。本有界实现关闭app全局minimum-width/style；Temp8、Face/raster sibling及原版动态cache freshness仍独立。

BYTE cache的两条重叠红128/蓝128 LC得到Temp cache `(83,0,170,191)`，100%纸色 `(127,64,192)`、50% `(191,160,224)`、mode2 `(83,0,170)`。将蓝LC alpha设0，normal1纸色为 `(255,127,127)`；同一序列Motion AA2对照因scratch覆盖而透明。因此Temp用共享stored Plain1x kernel、owner尺寸/origin0，与Motion的document尺寸AA2源独立。完整graph、source预留、准备、scratch、LC缓存及typed transfer共享打印账本，包含前序owner及空cache；cost准备和render均接受取消。

Paint `0x21200000` 和Select `0x20800000` 另准入owner32/64及有限正owner DPI且满足既有cache context数值边界，使用独立actual-depth normal2 LC/Face cache。六种canonical child为Pure/Vert Line `0x21110001/0x21120001/0x21210001/0x21220001` 及Face `0x22100001/0x22100002`。完整ownership、已认证轮廓、solid/gradation/embedded Texture材质与有界metadata仍遵循[Paint证书](../vector-paint-contract.md)。Child raw/typed位置为零、density100，mode1或exact Face22100001的mode4；metadata匹配owner或使用原生depth0、DPI×16、尺寸全零或owner×16 tuple。Border验证但不作为普通child绘制。隐藏owner仍绘，隐藏child先完整准入再过滤发布。

Cache逆child、正序LC/Face，每child一次flush、owner一次AA2 resolve；使用LC/Face保存材质，不走普通Line Common-mask或650B10归一化。Owner尺寸先裁剪cache，同DPI外层typed32/64→32再仅一次应用raw ownerXY及浓度，忽略owner typed position；mode2强制opaque100%，mode4继续下层。Null runtime cache完整准入后跳过。BYTE cache中同child的红128/蓝128 Face得到蓝cache `(0,0,255,128)`、纸色 `(127,127,255)`；分开child得到cache `(83,0,170,191)`、纸色 `(127,64,192)`，owner50%则为 `(191,160,224)`。General、Text、Line、Temp、Paint、Select可共用同一print目标与saved栈Adjust规划。

静态依据为PaintMan ASM924659–924741的62E720 LAYP-off/null-cache/typed终端，924757–924768的62E800→+E4，926829–926938的62FC10逆序可见child、LC/Face分派与最后resolve，966107–966136的646E20正序Face及每child flush，以及668736–668785的保存材质。原版print读取当前normal1/2 cache，不选择AA；重建采用关闭minimum-width/style的有界AA2 producer，与Temp normal1及普通Common-color Line独立。LAYP开启及原版动态cache历史仍独立；exact2/4/8倍见下文高DPI打印profile；[WORD打印profile](#cel-paint与select的word打印缓存)保留actual64 cache精度及独立flush结果。同DPI全部owner mode在外层单次查表。私有cache保留fresh-load每逻辑tile及edge padding的透明白backing，保留renderer已有tile、补齐缺块且不Optimize；opaque带任意非空表（含identity）因此在空白样本也走present-sample算术。

Paint/Select首刷有独立静态链：两vtable均+40=620ED0、+44=62EDC0→62EA60新建helper（ASM2918108–2918130/2918170–2918193/925357–925367/925015–925028），随后上述全页刷新。Normal2的+5B0非零、+5B4=2、+630=1（794553–794594）；5DD2D0在无flush时跳过，否则target32选648FD0并把630传compose flag（789541–789547/789705–789721/969922–969923）。Alpha sum0且flag1时不写目标（970124–970135），正sum平均后alpha0也经647EB0跳过（968036–968038），故fresh SDK32白A0及未写padding保持白。政策限完整加载重建，原版后续partial-ClrRect历史独立。

Paint准备与print源、target、前序owner、graph、材质snapshot、scratch及typed transfer共享账本。Decode前预留wire扩展，eager图像展开前projection已包含前序storage；Face-only与非空LC混合后端保留各自query-domain准入。实际renderer重复准备前预留保守第二份work allowance，再生成输出cache。Plan已预留dense像素backing，render前收费block metadata，missing block初始化在分配前收费。有界codec/projection前后poll，cost准备与实际render内部传stop token。打印throwing facade传播坏输入/超限/取消，普通compositor保留optional失败语义。源bytes、runtime cache extent、visibility及history均不修改。

Ruler `0x40004000` 另准入owner32/64及有限正owner DPI且满足既有cache context数值边界，child为exact combined `0x40000001` 及四种普通Pure/Vert Line companion。完整extension/base所有权、saved endpoint profile、隐藏sibling、raw circle限制与累计投影预算遵循[stored Ruler证书](../vector-owner-rendering-contract.md#32-ruler-draw-order)。Companion可持有Ruler命令借用的几何，但不独立绘制。Child Common visibility及color参与，尺寸、depth、DPI、raw/typed位置、浓度与mode均不选择cache。每物理块的每child先设Common材质；forward LC只要外gate相交就换材质，即使MC gate阻止出墨，后续circle仍继承；LC gate未命中则材质不变，下个物理块重新从Common色开始。

有界normal2逆child、正序command、每child一次flush、owner一次resolve；owner尺寸先裁cache，同DPI print外层仅一次应用owner rawXY及浓度，忽略typed owner位置。mode2强制opaque100%，mode4继续下层，Adjust在resolved cache单次查表。Fresh-load白A0逻辑块及padding保留，空owner也如此，因此opaque带表走present-sample算术；null runtime cache完整图准入后才跳过。32-bit cache的Common红128 circle及蓝128 LC后接circle的100%纸色分别为 `(255,127,127)`、`(127,127,255)`，50%分别为 `(255,191,191)`、`(191,191,255)`；同child后LC覆盖AA scratch，不同child先合成再owner resolve。

静态依据为PaintMan ASM2918299–2918355的Ruler vtable 620ED0/62EA60、print62E720和producer62E800/626390，910574–910655的逆序可见Ruler child、RTTI-only绘制及一次owner resolve，942192–942306的Common材质、正序Ruler及每child flush。Ruler共享上述完整加载62E820、normal2 compose1与白A0证明。原版print消费当前cache，不选择AA；重建关闭minimum-width/style。Host libm circle像素不认证原版x87 runtime一致。LAYP开启与原版动态cache历史独立；exact2/4/8倍见下文高DPI profile。

Ruler cost准备直接借用decoded源并接受print stop token及storage/work seed；prepare内部从初值仅计前序storage一次，空batch也保留，无需为挂seed深复制geometry。完整隐藏准入先于visibility过滤，source预留转给可见survivor；实际render前增加保守重复准备work allowance，再在分配前收费block metadata及每missing block初始化。源bytes、runtime cache extent及history不改。

Shape `0x40002000` 另准入owner32/64及有限正owner DPI且满足既有cache context数值边界，child为exact combined `0x40000002`、四种Pure/Vert Line及两种Face companion。[Stored Shape证书](../vector-owner-rendering-contract.md#33-shape-draw-order)在visibility过滤前验证完整Border、sibling所有权、saved endpoint profile及solid/gradation/内嵌Texture材质。Companion仅持有借用记录，不独立出墨。Child Common仅visibility参与，color、raster尺寸/depth/DPI、raw/typed位置、浓度与mode不选择cache。

有界normal2按child逆序、command正序；command先以保存LC外框（无Line则Region外框）对物理块做非空交集，再Line→Region首Face分别flush，最后一次owner resolve，内层saved gate保持。32-bit cache的Red128 Line加blue128 Face得cache `(170,0,83,191)`，100%纸色`(192,64,127)`、50%为`(224,160,191)`、opaque mode2为`(170,0,83)`。同DPI外层typed32单次应用raw owner XY、浓度或opaque100%及Adjust，mode4继续下层。Fresh白A0 backing与padding覆盖所有逻辑块及空owner；null cache完整准入后跳过。LAYP开启、minimum-width/style及原版动态cache历史独立；exact2/4/8倍见下文高DPI profile。

静态依据为PaintMan ASM2918356–2918417的Shape vtable load620ED0/62EDC0、print62E720及producer62E800/626610，910818–910899的逆序可见Shape-only child及最终resolve，942440–942496的normal2正序command，以及697606–697692的5A86F0 LC-or-Region外gate、Line后首Face与分别5DD1C0。Shape共享上述完整加载、normal2 compose1及白A0证明。原版print消费已按设置生成的cache；此有界重建不认证原版AA选择或runtime像素。

Shape cost准备借用decoded几何，接受stop及可累加前序storage/work seed，空集合也保留；累计work在Line/Face plan、query证书、gradient快照与Texture解压之前进入准入。Deferred Texture recipe保留encoded bytes直到完整准入闭合。实际render另计保守重复准备work allowance，dense block metadata及missing-block初始化在分配前收费。Decoder前后poll，cost/render及逐tile快照内部接受stop；不声明codec或解压器逐record取消。源bytes、借用reservation和runtime cache状态不变。

Frame `0x40001000` 另准入exact nonopaque/nonraster Origin `0x40001008` 与Camera `0x40002008` child，content owner pass不出墨；后置owner/child正序绘制保留两级visibility，与current身份无关。既有[Frame几何](../frame-move-contract.md)提供document-DPI outline、40段圆角safe area和6段registration marks。Origin读BaseInfo lengths2/3，保留陈旧payload point cache；Camera将saved local point加owner raw XY。Child raster字段、owner/child浓度/mode/depth/DPI、固定色、Adjust及vector cache状态不选择此terminal。所有known payload含隐藏child均验证24字节framing，仅可见几何求值有限scale0..1000、angle±180及int32证书。

Outline为width1 opaque替换；safe area与marks以alpha64画在保留alpha的补色图后方。Destination BYTE alpha为A时，remaining=255-A，weight=(65*remaining)>>8，RGB减((255-sourceRGB)*weight)>>8，alpha=255-((191*remaining)>>8)；destination A0先置白。它独立于普通/255 typed终端。Headless默认Origin/Camera RGB为(100,100,100)/(42,38,145)；私有adapter接显式Color64设置，读取各WORD高byte、忽略preference alpha。空白单mark raw为(217,217,217,65)，中心交叉为(188,188,188,114)；opaque内容遮住辅助线，outline仍替换内容。

静态依据为PaintMan ASM2916967/2916972的Frame空+A8及独立+BC61ED90，116263–116280/116531–116550的两个target32，116655–116667的正序exactFrame后置pass，897551–897601的owner可见性/正序child，937272–937304的child可见性及颜色，937353–937421/937453–937549的outline/alpha64 helper，以及116741–116758的Frame后Optimize与448320 finish。RcwCmn264781/214726–214750/218789–218817/171231–171255闭合identity整页ChangeResolution→CopyAll保留raw alpha，264836/214164–214266闭合DrawSegment2及shift8 mixer。原版任意缩放/设备和x87几何像素仍未验证。

私有prepared image保留content alpha与按值Frame segment plan，source/graph/target/geometry/遍历/取消共享账本；segment在首写前收费，长遍历内部poll。公开CPU在document尺寸stamp Frame后opaque白纸finish；实际QImage依既有顺序raw content→有界Qt FastTransformation→最终尺寸1px Frame→白纸finish，QImage backing/缩放/访问纳入共享保守账本。无Frame绘制时保留原先opaque后缩放，因Qt ARGB32 scaler会舍入部分alpha RGB；八组独立alpha验证兼容。变尺寸Frame保留既有现代raw ARGB32 adapter行为，不认证原版ChangeResolution。公开签名、源bytes、Origin cache、history及schema不改。

Exact Adjust `0x40000200` owner及非opaque、非raster的 `0x40000010` child在绘图前按完整saved栈绑定RGB表。共享[Adjust planner](adjust-render-contract.zh.md)保留saved Adjust可见性、child正序合表、由下一个非Adjust owner消耗的单pending restore（包含隐藏owner及空Text）、当前会话表、安全BYTE identity和unsafe helper拒绝。Adjust自身不出墨；Content打印仍包含隐藏的非Adjust owner，Text虽消耗one-shot scope但忽略被分配的表。

General同DPI RGBA32/64在各source浓度/white-key/opaque终端前查表；同DPI普通Line及Temp仅在resolved cache的外层查一次。Present mask、scaled bitmap及RGB24 leaf忽略表。General opaque缺块用mapped-white RectFill的>>8，与present A0的/255独立：反转white后missing为 `(1,1,1)`、present clear-white为 `(0,0,0)`。非空表保留原source精度的white-key判断：WORD near-white在identity表下仍参与，即使转高byte后为白；mapped white不再次key。最终纸色不再查表。

普通Line/Vert-Line和Temp私有cache模拟完整加载的首次刷新：每个逻辑256×256块均持有透明白backing（BYTE BGRA FF FF FF 00，WORD RGB48白/A16零），包含edge padding，即使没有draw command。打印保留producer已有tile，在typed transfer前补齐所有缺块，不Optimize此缓存。同DPI终端下，mode2带任意非空表（含identity）在完整逻辑cache内走present-sample终端。Red inverse且G/B不变时，空white A0纸色为 `(0,255,255)`；误用missing会得到 `(1,255,255)`。Null runtime cache仍在分配前跳过。

首刷链为620ED0→owner+44→62EA60新建helper，children读完后全页62E820(empty,nullptr,0,0)（ASM901697–901701/901819–901850）；63ED70保留SDK32默认clear color（951615–951657）。每逻辑块进入5E0340的write AutoLock及MoveCursor/GetCurrentBlock（924854–924950/794487–794492/794554–794585）；rcwCmn Lock1/LockBlock分配并清缺块（166570–166585/149633–149647/149279–149338），Initialize/ClearBlock以0x00FFFFFF填满整个物理块（144261–144262/144321–144340）。Ordinary零Raster8 coverage跳过，650B10保留A0（PaintMan974969–974974/982104–982111）；Temp normal1跳过source A0且无AA companion resolve（968036–968038/789541–789547）。Loader/refresh尾部不Optimize。

打印从saved graph私有重建fresh cache，不复现原版后续partial-refresh历史。原版重复edge ClrRect可能保留black A0，该历史仍在本profile外；共享通用producer保留自身稀疏拓扑。准备阶段已预留dense cache像素backing，打印另在分配前收费block metadata及missing-block初始化工作量，传播取消并保留源。

原版Adjust+A8指61B270，配对PE字节C2 0C 00即ret12（vtable9E34E4+A8，ASM2916883/891369）。448230保存原source指针（115924–115926），448720仅清draw packet。63C4A0独立读owner+F0/F4/F8并传RGBA leaf（948048–948084/948213–948268）；43FE40完整栈及61B350 child合表建立绑定/scope（103431–103446/103654–103668/891460–891516）。因此零packet不代表Adjust全栈no-op。Planner storage/work、retained witness、cache生成及打印目标共享存储和工作量计数，取消不发布；inactive payload仍验证bounded framing，active unsafe archive helper保持原拒绝政策。

最终32to24传输对非零alpha保留raw补色RGB，零alpha写白；公开Raster将纸面像素存为opaque。因此50%红字形在白纸上为`(255,128,128)`，重合red→blue mask为`(192,65,128)`，不unpremultiply也不再次乘alpha。可见非空density0/离页child仍先验证字体/owner。字体遵循显式主线程/QGuiApplication及既有point/pixel/coordinate/mask限制。Raw源元数据、target padded backing、payload/decode、字体scratch、bitmap、零placement描述及paint访问共同核算存储和工作量。当前页面适配器每轴最多 20,000 像素。这些计数不表示进程峰值内存。

默认cel_print_image在可选core字体后端可用且图满足认证域时选择Color路线，包含有界非空NotPrint；下文[显式family span](#notprint保留原始source索引)支持Color/LayerPalette过滤并保留原索引；core字体关闭时保留显示cache fallback，启用后真实错误直接传播。Output_size保持上述有界现代Qt adapter，仅含Frame的graph查询既有QSettings颜色；其他owner/child域保留fallback。显式General LayerPalette会话见下文，其他LAYP producer、完整FILE_PRINT及实体打印仍独立。

原版非空NotPrint列表并非正常整表scan：448620只载首项，非匹配owner循环不推进entry或到达终止。既有std::find是明确的现代安全修复；不重现死循环，也不宣称原版具备正确scan。显式span与QImage设置路线共享这一安全membership修复，见下文。

静态依据为PaintMan ASM116004–116111的448620收集/异常列表循环，116202–116313/116374–116407/116484–116498的448720固定32位文档目标、零packet和直接owner遍历，以及919150–919189/956625–956864的Text遍历/早返/blit。导出ASM在115998折叠448320；其final transfer已独立静态读取配对PaintMan.exe的VA448452–4484A4：shift/test alpha，零选RGBFF，非零抽取原RGB，再opaque写出；后续resolution转换见116531–116598。Qt字形仍为现代adapter。

Frame打印在macOS arm64十二项focused通过：CEL Frame Print300083、CEL Shape Print1189、CEL Ruler Print2226、CEL Paint Print1222、CEL Adjust Print2131、CEL Temp Print2220、CEL Line Print2222、General Print Depth19798、General/Text Print5764、Text Print5097、unavailable QImage adapter6及Frame Move215 checks。新增覆盖独立safe-area端点和raw alpha65/114字面量、opaque/部分alpha内容、owner/child正序覆盖、visibility/忽略字段、Origin/Camera权威位置、rotation/scale0、负endpoint裁剪、preference高byte色、CEL/DGA重开、实际QImage与部分浓度Shape混合；变尺寸实际图仍1输出px outline，八种alpha保留无Frame Qt缩放像素。共享storage/work、首写前拒绝、分配失败及late取消保留源bytes。命令见英文合同；不构造widget/printer，不执行原版、Windows或实体输入。

Shape打印在macOS arm64十项focused通过：CEL Shape Print1189、Vector Shape Render10241、CEL Ruler Print2226、Vector Ruler Render982、Stored Line367、Stored Render Costs75、Batch Driver77、Shape Gradation12510、Shape Selection15258及CEL Paint Print1222 checks。新增用独立纸色字面量区分Line/Face flush、command/child顺序及首Face借用；覆盖浓度/mode、Common字段独立、raw/负位置、saved gate/profile、仅所有权companion、真实solid/gradient及raw/compressed1/32/64bit Texture、隐藏/null cache、Adjust、fresh空白/edge backing、CEL/DGA重开和实际QImage。空/非空seed精确加算且借用reservation不改；allocation sentinel证明前序work/storage余量不足在Texture解压或sampler快照前拒绝。Limits及late取消不发布部分图像。命令见英文合同；不构造widget/printer，不执行原版、Windows或实体输入。

Ruler打印在macOS arm64七项focused通过：CEL Ruler Print2226、Vector Ruler Render982、Vector Shape Render10241、Stored Line367、Stored Render Costs75、CEL Paint Print1222及Batch Driver77 checks。新增用例覆盖Common/LC材质及浓度字面量、同child覆盖与跨child合成、block复位、LC/MC gate区分、四种真实companion语法及不独立出墨、隐藏竞争ownership、忽略child carrier字段、raw/负owner位置、cache裁剪、endpoint profile、CEL/DGA重开、Adjust、opaque fresh空白/edge块、null cache和实际QImage consumer。空/非空cost seed均精确累加，借用reservation不变；无效seed、累计存储及late取消拒绝完整输出。相邻Shape/Line及Motion helper行为同样回归；命令见英文合同。不构造widget/printer，不执行原版、Windows或实体输入。

Paint/Select打印在macOS arm64七项focused通过：CEL Paint Print1222、Vector Paint Document4320、Stored Render Costs75、CEL Adjust Print2131、Line Print Topology627、CEL Temp Print2220及Batch Driver77 checks。新增用例区分同child覆盖与跨child AA合成、BYTE浓度舍入、六种child alias、LC/solid/gradation/Texture保存材质、隐藏owner/child、raw及负XY、owner裁剪、native零metadata、opaque/normal/mode4栈行为、resolved cache单次Adjust、有效identity表、fresh空白及edge块、同tile A0、null cache、CEL/DGA重开及实际QImage consumer。共享源/cache限制、无效seed、重复准备工作量和late取消均保持完整私有发布。既有Document与Motion helper专项保留独立准入及像素；命令见英文合同。不构造widget/printer，不执行原版、Windows或实体输入。

Fresh-load cache及Adjust打印在macOS arm64五项focused通过：CEL Line Print Topology627、CEL Adjust Print2131、General Print Depth19798、CEL Line Print2222及CEL Temp Print2220 checks。Topology专项以纸面颜色字面量区分present透明白、absent及black A0，覆盖空owner、edge tile、已有墨迹、负原点、逻辑裁剪、源保留、CEL/DGA重开及实际QImage consumer；另验空块分配期间取消、dense backing存储及初始化加transfer累计工作量。Adjust专项保留scope、算术字面量、unsafe/current/stale表及旁路覆盖。命令见英文合同；不构造widget/printer，不执行原版、Windows或实体输入。

Temp的macOS arm64七项focused通过：CEL Temp Print2220、CEL Line Print2222、Stored Line367、Native Line Output1747、General/Text Print5764、Text Print5097和关闭能力QImage adapter43 checks。Temp专项覆盖LC/Common材质、同plane/跨plane逆序、独立normal1/Motion AA2 alpha0字面量、四个实际Pure/Vert语法、endpoint profile、raw位置/裁剪、hidden/null cache、CEL/DGA往返、Text/General/QImage混合、累计存储及取消。不构造widget或printer，未执行原版、Windows或设备；命令见英文合同。

完整General depth/DPI扩展在macOS arm64通过五项focused：General Print Depth19798、General/Text Print5764、Text Print5097、关闭能力QImage adapter6及Native Line Output1747 checks。新增depth专项覆盖独立彩色mask/浓度字面量、WORD高byte材质、有色下层下present-zero与absent-block的owner2行为、child5白色mask、2/4/8倍采样和fixed alpha、奇数2倍物理padding、不完整边缘cell、tile256/负原点、满coverage域外DPI/no-op、RGB24有界/越界coverage、实际Text混合及真实QImage输出。既有mixed专项保留叠层、rawXY、隐藏owner、坏输入和后期取消回归。源backing、payload和history不变。命令见英文合同；不执行原版、UI、Windows或设备。

此前纯Text验证在macOS arm64七项focused通过：CEL Text print5097、关闭能力QImage adapter6、Text View DPI8778、Text Image DPI49319、Text Density9314、Text MotionCheck9049、Preview6425 checks。打印专项覆盖两family、child/document DPI比例0.5/1/2、浓度0/1/50/100、隐藏owner/child、owner2/4、child逆序交叠、纸色字面量、负裁剪、外部cache隔离、空字符串、失败/取消和累计限制；直接调用既有cel_print_image QImage入口及output_size/现代family排除，不构造widget或printer。关闭能力专项直接编译无私有Qt capability的实现，并用合法legacy cache调用真实QImage adapter，未另跑完整关闭配置。未执行原版、UI交互、设备、Windows、真笔或鼠标验证。CEL/DGA/PFF schema不变。

## CEL Ruler与Shape的WORD打印缓存

`render_cel_text_print_image(data,CelPrintTextFonts::None,stop)`按完整stored-graph证书准入同DPI Ruler/Shape32/64。私有normal2 cache取owner实际depth，保留WORD材料、flush/resolve及既有mixed低BYTE收窄；临时carrier metadata与actual cache深度一致，外层General typed consumer转到document-sized target32。八字节backing沿实际render plan计费。Line/Vert保留各自print depth证书；Temp WORD normal1及Paint/Select WORD cache见下文独立合同。

Print沿原版zero draw packet，force-density/copy均0，没有image root-count/straight。蓝WORD A32768经`A8=(As16*(257*D8+1))>>24`、`D8=rtMulDiv(255,owner_percent,100)`，density1/50/100得到A1/63/128，在初始white/A0 target上的raw complement为 `(254,254,255)`、`(192,192,255)`、`(127,127,255)`，paper finish保留非零alpha RGB并强制opaque。独立BYTE A128在owner50为 `(191,191,255)`，不能先缩WORD再乘浓度。

Owner rawXY/浓度在resolve后仅一次应用；隐藏content owner仍打印，child完整准入后按visibility过滤，owner4继续下层。Owner2 opaque100对fresh白/A0也走present leaf，null cache完整准入后跳过。Adjust对resolved WORD cache单次查表；inverse BYTE表下蓝/A32768/owner50纸色为 `(255,255,192)`，opaque空白为black。SDK64每逻辑块及padding保留RGB48白/A16零；八字节tile、重复准备、metadata、空块初始化及typed访问共用前序存储和工作量计数和取消。

内容alpha保留至Frame后置pass：蓝WORD/owner50的intermediate `(192,192,255,A63)`经一次标准gray helper得`(163,163,226,A112)`，paper后为opaque `(163,163,226)`。实际QImage consumer使用同prepared32图像，无Frame时保留先opaque后Qt缩放。公开signature/ABI/native格式、源bytes、runtime cache extent及history不变。有界NotPrint、LAYP-off、同DPI、有界normal2/关闭minimum-width及style和既有材料证书仍适用；原版AA选择、partial refresh、printer及平台像素仍独立。

静态依据为PaintMan ASM116202–116280/116374–116407的448720 fixed32/zero0x38 packet，2918299–2918417/924721–924741的Ruler/Shape/null 62E720，950927–950975/947900–947909/948242–948269的same-DPI actual64→32 64DE10，977933–977942/978608–978638/978765–978778的WORD浓度/查表，116004–116111不检查content visibility的收集，116531–116598/116655–116667/116738–116759的Frame先于paper，以及原PE VA448452–4484A4的448320 raw RGB/A0白纸结束。[WORD参考cache证明](light-table-render-contract.zh.md#depth64既有参考缓存)提供共享owner-depth继承、SDK64白A0及WORD材料/resolve锚点；print仍独立no-copy/no-straight。

`paintman_cel_vector_cache_depth_print_contracts`通过3304项CPU/QImage检查，覆盖数值mode1..5/density0/1/50/100、WORD/BYTE纸色差、finish前A63、隐藏owner、单次Adjust、rawXY/cache裁剪、低层General/null、实际Frame alpha、CEL/DGA重开、gradient及raw/compressed1/32/64 Texture、saved profile、QImage像素/缩放、八字节成本、隐藏edge块、坏图、分配前限制及late WORD-tile取消。MacOS arm64十三项focused print/WORD reference/primitive通过，命令见英文合同；不构造widget/printer，不执行原版、Windows或实体输入。

## CEL Paint与Select的WORD打印缓存

同DPI print准入serialized Paint212/Select208 owner32/64及六种已认证LC/Face child。`62EDC0→62EA60→63B280`按owner实际depth创建helper；有界normal2在saved材料、每child flush及owner resolve中保持该深度，临时carrier再选actual32/64 typed leaf转target32。它消费owner-sized stored cache，独立于LightTable的document-sized target32直接重绘。Child metadata保留上文严格打印证书与原生depth0/DPI×16 tuple，不导入reference专用放宽。

Print的zero packet关闭force-density和copy，故Paint212与Select208一样使用保存的owner百分比，不执行LightTable的212 density100预处理。蓝WORD A32768在owner50得intermediate `(192,192,255,A63)`、opaque纸色 `(192,192,255)`；BYTE A128则为 `(191,191,255)`。Mode1/3/4/5走normal并继续下层，只有mode2强制opaque100。外层单次Adjust、rawXY、隐藏content owner、完整隐藏child准入和null-cache跳过遵循共享print政策，alpha保留至既有Frame后置pass。

Producer正序绘制全部Face，每child只flush一次，不借用Shape首Face及Line/Face分别flush的政策。同child两个红/蓝WORD A32768 Face最终为蓝A32768，纸色 `(127,127,255)`；分属两个child时，648000把合成WORD按低BYTE收窄，随后resolve读取alpha高BYTE0，compose1保留初始white/A0，得到白纸。部分LC/Face跨child重叠同样保留该WORD行为，不能替换为BYTE cache或理想全WORD alpha合成。

八字节cache backing在Face-only eager Texture解压前预留，并与先前target/table/source共用存储；mixed LC/Face仍保留deferred路径。压缩的 32 位纹理用例核对是否在解码前计入每像素八字节的全部缓存。Cache metadata、重复准备、隐藏资源、完整white/A0 edge tile及padding、work与取消仍遵守共享私有发布边界。源bytes、runtime cache extent、history、公开ABI及native schema不变。

静态依据为PaintMan ASM2918125–2918167/2918188–2918230的双owner vtable，925005–925024/946133–946148/947447–947460/951605–951639的fresh actual-depth helper，116263–116280/116374–116407的fixed32 print target/zero packet，924721–924741/950927–950975/947900–947909/948242–948269的null gate及64DE10，926829–926938/962828–962880/966107–966136的逆ordinary child、正序LC/全部Face及每child一次flush，675593–675631/668644–668709的WORD材料，以及969666–969675/968226–968263/970284–970308/970444–970453的低BYTE收窄与resolve。共享WORD浓度/Adjust和raw纸面证明见上文Ruler/Shape打印节。

`paintman_cel_paint_cache_depth_print_contracts`在macOS arm64通过1963项CPU/QImage检查：独立区分WORD/BYTE浓度、同child/跨child结果，覆盖双owner、数值mode1..5、六alias、CEL/DGA重开、raw/负XY及裁剪、严格/native-zero child metadata、隐藏/null、下层General、inverse Adjust、真实gradient及raw/compressed1/32/64 Texture、实际QImage像素/缩放、八字节计费、解压前拒绝、隐藏edge backing及late WORD-tile取消。十四项focused print/material/budget/driver通过，命令见英文合同。有界NotPrint、LAYP-off、同DPI及有界normal2/关闭minimum-width与style仍必需；不构造widget/printer，不执行原版、Windows或实体输入，高DPI见下文独立profile，其他比例沿下文完整DPI分派；原版动态cache历史仍独立。

## CEL Temp的WORD normal1打印缓存

同DPI Temp20000200 owner32/64用actual-depth、owner-sized normal1 LC cache，支持四Pure/Vert alias。Fresh helper继承owner depth；Temp32/64绕过AA设置分支和普通650B10 Common-mask归一化，逆child、逆LC将保存Color64直接写cache，不使用companion flush或AA resolve。Child仅光栅相关的Common字段不决定cache尺寸、材料或位置；普通Line221/Vert24464遵循下文独立Raster8 default-skip证书。

私有Temp print producer保留合成后alpha0的WORD样本。Full-pixel WORD leaf把计算后的RGB及alpha按低BYTE收窄：saved `[red A129,blue A128]`先绘blue128，再绘effective red128，得到WORD `(255,0,255,0)`；两条同alpha的black LC得到 `(0,0,0,0)`，两者均须发布到cache。新sourceA0不写；targetA0遇到非零source完整复制新WORD材质。Scratch从white/A0开始，既有resolve循环发布clipped touched bounds内全部样本，未写位置和physical padding仍为SDK64白A0。此政策仅属于actual64 Temp print；通用output、Motion、LightTable、BYTE及AA2保留独立发布政策。

外层64DE10在local cache生成后单次应用owner浓度/raw XY和已绑定BYTE Adjust。Mode1/3/4/5走normal并继续下层，mode2强制opaque100。上述两种latent A0在normal为白纸，mode2无表或identity为黑，mode2 inverse为白；未写white/A0则mode2无表为白、inverse为黑，因此不能只按source alpha判断opaque缓存样本是否重要。单WORD `(11FF,22AB,3377,8080)`在owner50纸色为 `(197,201,205)`、mode2为 `(17,34,51)`。蓝A32768在owner50保留A63供Frame消费，纸色 `(192,192,255)`，区别于BYTE A128的 `(191,191,255)`。

隐藏content owner仍参与，全部saved LC ownership、数值/profile认证及成本包含隐藏child，之后才过滤；null cache仅在完整准入后跳过。实际八字节dense cache、既有scratch、重复准备、tile metadata、空块初始化及typed访问共用前序存储和工作量计数；A0发布在既有clipped loop内完成，无新mask或image pass。空/全隐藏cache仍补齐每逻辑white/A0 tile及edge。取消不发布部分结果；native bytes、外部cache extent、history、公开ABI及文件schema不改。

静态依据为PaintMan ASM925015–925024/946134–946148/947447–947460/951604–951644的actual-depth helper，924824–924850/922547–922558的Temp AA0及直接producer，794567–794585/962833–962853/789413–789417/789541–789547的normal1 direct target/逆LC及无flush/resolve，968182–968185/968226–968277的648000 sourceA0返回、低BYTE写及targetA0复制，923184–923212/950927–950975/948244–948268的null及typed64→32，978002–978079的opaque忽略sourceA，以及rcwCmn ASM144388–144391/144541–144560的SDK64整块白A0。普通Line/Vert64还执行fixed-DWORD 650B10（PaintMan922815–922856/982093–982109/982177–982183），其独立格式行为不由Temp推断。

`paintman_cel_temp_cache_depth_print_contracts`在macOS arm64通过5196项CPU/QImage检查，覆盖非白及全black A0精确cache、同child/跨child逆序、全部数值mode/浓度与无表/identity/inverse、sourceA0保持、非重复WORD、四alias、saved端点profile、仅光栅child字段、CEL/DGA重开、hidden/null图、raw/负XY及裁剪、下层General、实际QImage像素/缩放、八字节storage/work可加、分配前拒绝、隐藏edge backing及late WORD-tile取消。十七项focused print/output/stored-cost/primitive/reference通过，命令见英文合同；不构造widget/printer，不执行原版、Windows或实体输入。有界NotPrint、LAYP-off、同DPI、minimum-width/style关闭仍适用；Temp8、原版动态cache历史仍独立；exact2/4/8倍DPI遵循下文独立终端。

## CEL Line与Vert-Line的WORD缓存分派

同DPI普通Line221/Vert244 owner32/64打印要求exact Vert21210001/21220001 child及既有stored-profile、有界normal2/关闭minimum-width与style证书。全部隐藏sibling仍参与ownership、attachment、数值及资源准入；只有私有print准备允许actual64，普通display-cache仍限32。Child仅光栅相关Common字段不选择此cache，Common色能否写入由实际source/target depth分派决定。

Owner helper继承owner64，但每个Vert helper始终Raster8，完整加载首建亦如此。644F80设置其Common固定色后通过63E860转移，同DPI selector0调用63C4A0；target64 switch只接受source32/64，source8进入default skip，没有Raster8→WORD颜色fallback。因此fresh owner64 cache即使red/blue/重叠mask非零，也保持WORD RGB白/A0。实现仍生成每个可见Raster8 mask，保留实际准备、工作量及取消，不虚构WORD Common色混合。

后续650B10将物理cache按DWORD解释，读byte3、步进4并保留实际row stride。Fresh WORD像素为 `FF FF FF FF | FF FF 00 00`，两个假alpha分别255和0，均跳过；仅在完整加载fresh-white不变量下可等价省略该归一化。逻辑块及完整256×256 padding仍白/A0，不由此认证任意旧cache字节、partial-refresh历史或raster sibling。

既有actual64→target32外层终端单次应用raw owner XY及保存浓度。Mode1/3/4/5从A0不贡献颜色，包含mode4在内仍透出下层General；mode2强制opaque100，以白覆盖逻辑cache范围，完整inverse BYTE Adjust将present白映为黑。Normal mapped A0仍透明；null runtime cache在完整准入后对全部mode跳过。隐藏content owner仍参与，隐藏child仅在完整准备后过滤；Frame及raw白纸结束顺序不改。

Raster8、byte scratch、实际八字节cache、重复准备、metadata、空块初始化及typed访问共用前序存储和工作量计数。空图及隐藏图沿用同账本，default skip不绕过限制或取消；失败不发布部分图像，不修改native bytes、runtime cache extent、history、公开ABI或schema。Pure/Face/raster sibling仍在此证书外；非同DPI遵循下文完整selector profile。

静态依据为PaintMan ASM2918089/2918105/2918277/2918293的owner槽，925016–925024/946133–946148的owner-depth继承，965155–965167/965773–965778/963416–963434的fresh/refreshed Vert depth8，922765–922776/2919700–2919703/962242–962257的644F80 Common色及carrier转移，868643–868647/868712–868717/868758–868760/950968–950975的same-DPI selector0，948273–948280及原PE VA63CA90–63CA9C的source8→default63CC4D，922815–922856/982077–982195的fixed-DWORD650B10，923184–923212/948242–948269的null及outer64DE10，以及rcwCmn ASM144388–144389/144541–144560/149279–149338的SDK64整块白A0。原版block/logical裁剪见PaintMan924854–924941/794439–794492及rcwCmn145134–145150/145249–145319。

`paintman_cel_line_cache_depth_print_contracts`在macOS arm64通过4966项CPU/QImage检查，区分真实非零Raster8与不变WORD backing，覆盖BYTE红/重叠对照、双owner/Vert alias、全部数值mode和浓度、无表/identity/inverse、下层General及null、raw/负XY/裁剪、saved profile、CEL/DGA、仅光栅child字段、实际QImage像素/缩放、private/display准入、八字节成本可加、隐藏坏图/数值、分配前限制以及实际65536-byte mask和524288-byte cache分配取消。十七项focused print/cache/stored-cost/Preview/reference通过，命令见英文合同。有界NotPrint、LAYP-off、同DPI及完整加载cache重建仍必需；不执行原版、widget/printer、Windows或实体输入。

## CEL Temp高DPI打印缓存

本Temp20000200子域覆盖owner32/64及owner DPI恰等于document DPI的1、2、4、8倍，沿既有binary64 selector精确比较，不使用epsilon。Temp保留四Pure/Vert alias及stored normal1/关闭minimum-width与style证书；较低DPI、非幂比例、16/32倍及相邻浮点值在相同cache-context/graph边界内遵循下文完整selector profile。

Cache仍按owner空间生成：archived owner宽高、actual32/64 depth、实际owner DPI、raw base scale16、origin0，curve准备因此使用owner DPI。Layer/Plane临时carrier及Raster DPI均与owner一致，raw owner XY原样携带。完整隐藏图认证、私有normal1 WORD A0保持、全部逻辑white/A0块及padding、累计成本和取消都先于外层终端执行；null cache完整准入后跳过。源字段、外部cache extent、history、公开ABI及native schema不改。

Exact2/4/8倍DPI使63E860进入shrinking wrapper，各wrapper对target32只消费source1，故已准备的Temp source32/64不贡献RGB或alpha；不重采样彩色、不消费cache的Adjust查表、不强制mode2 opaque100，也不对白纸补缺块。全部数值mode1..5和浓度均保留下层；同DPI Temp继续独立saved-material/浓度/opaque/Adjust行为。实际source1 General对照仍执行既有2/4/8位图采样；即使此cache不消费分配的表，Adjust栈规划仍完整执行。

私有cache仍为owner-sized并按实际深度计费；高DPI skip不绕过隐藏畸形/数值输入、dense backing、wire和重复准备work、空块初始化、限制或分配取消。Document DPI1、owner DPI2/4/8是强分辨用例：owner-space curve step有效，误用document context则step0拒绝；有墨与全隐藏cache的分配均在no-op终端前实际执行。

静态依据为PaintMan ASM868643–868759的60D550精确比较/selector，950943–951025的63E860仅接0/−1/−2/−3，949531–949547/949181–949198/948802–948820的2/4/8 wrapper要求target32/source1，925015–925024/946122–946148/947447–947460的owner DPI/depth/尺寸，924824–924850/794405–794425的Temp normal1及actual-DPI curve step，949337–949376/949507–949520的raw owner XY，以及949425–949453的scaled density无same-DPI opaque分派。实现复用既有General scaled终端，不新增彩色resampler。

`paintman_cel_temp_print_dpi_contracts`在macOS arm64通过14377项CPU/QImage检查，覆盖32/64、三种高DPI倍数、四alias、数值mode1..5/density0/1/50/100、同DPI红及source1位图对照、identity/inverse、下层General/null/隐藏cache、CEL/DGA、raw/负XY/裁剪、actual-owner-DPI曲线准备、BYTE/WORD计费、畸形profile、精确比例边界、超大cache拒绝、有墨/空白tile取消和实际QImage像素/缩放。十五项focused print/output/LightTable/Preview通过，命令见英文合同；不构造widget/printer，不执行原版、Windows或实体输入。有界NotPrint、LAYP-off及有界fresh-cache准备政策仍必需。

## CEL Line与Vert-Line高DPI打印缓存

普通Line221/Vert244打印准入actual cache32/64及owner DPI恰等于document的1、2、4、8倍，有限正binary64比较无epsilon。Exact Vert21210001/21220001、完整stored ownership/profile及有界normal2/关闭minimum-width与style仍必需；Pure/Face/raster sibling独立，其他DPI比例沿下文完整selector profile；不扩大ordinary display-cache或direct LightTable准入。

正式owner cache和每个Raster8 helper都取owner DPI，cache WH保持archived owner尺寸、base scale16/origin0，不按document ratio缩小。内层owner/helper DPI ratio仍1，target32继续消费真实Common-color mask，target64仍source8 default skip而保持fresh白/A0。几何和curve step取actual owner DPI；私有producer仍生成可见mask、完整逻辑backing及padding，并对隐藏图完整准入、按actual32/64计费。

只有cache→document外层才见2/4/8比例，其scaled wrapper只消费source1，已准备的cache32/64在全部数值mode/浓度下均不贡献像素。Mode2不封住范围或补白，inverse/identity Adjust不会被此cache消费，saved栈表规划仍完整执行，下层General仍可见，raw owner XY原样携带。同DPI BYTE Common色与WORD default-skip/opaque保留独立终端；两域的null cache都在完整准入后跳过。

实际owner-sized cache、Raster8/scratch、重复准备、graph storage、空块初始化及typed metadata访问仍共用存储和工作量计数。源bytes、外部extent/history及schema不改；default skip不提前退出准备，隐藏坏图、无效profile、资源限制及真实mask/cache分配取消均在部分输出发布前拒绝，公开ABI不变。

静态依据为PaintMan ASM925016–925024/946122–946148/947447–947460/951621–951644的正式owner DPI/WH/depth，965155–965167/963421–963432的Raster8 owner DPI，922701–922737的内层ratio16/context，948171–948186/948273–948280的内层target32 Common材料及target64 default skip，794416–794425的actual-DPI curve step，868648–868679/951017–951024/951006–951013/950995–951002的外层exact2/4/8 selector，以及949531–949534/949181–949185/948803–948830的source1 gate。共享外层终端/raw XY见Temp高DPI节，fresh字节不变量见Line/Vert WORD节。

`paintman_cel_line_print_dpi_contracts`在macOS arm64通过27320项CPU/QImage检查，覆盖双owner/Vert alias、32/64、全部高DPI倍数、mode1..5/density0/1/50/100、BYTE同DPI红/source1位图对照、actual-owner-DPI曲线、identity/inverse、下层General/null/隐藏cache、CEL/DGA、raw/负XY/裁剪、精确边界、实际深度成本、隐藏坏图/数值、超大cache拒绝，以及65536-byte Raster8和262144/524288-byte cache分配取消。实际QImage像素/缩放覆盖两owner/深度/倍率；十七项focused print/cache/cost/LightTable/Preview通过，命令见英文合同。不执行原版、widget/printer、Windows或实体输入；有界NotPrint、LAYP-off和完整加载重建仍必需，原版动态cache历史独立。

## CEL Ruler与Shape高DPI打印缓存

Ruler/Shape打印准入actual cache32/64及owner DPI恰等于document的1、2、4、8倍；有限正binary64按精确相等比较，无epsilon。完整stored graph、saved profile及normal2证书仍必需，Paint/Select打印沿下文独立高DPI LC/Face证书准入。

Helper保留archived owner宽高、actual depth与owner DPI，base scale16、origin0及有界AA2准备政策不改，Layer/Plane临时carrier及Raster DPI与其一致。Curve准备取owner DPI，circle细分保留radius/base-scale规则。此cache路径传入null matrix，Shape材料仍按cache-local raw8查询；raw owner XY由外层消费，child raster-only字段不替换document DPI或移动材料相位。

Exact2/4/8倍使外层General缩小wrapper只消费source1，已完整准备的32/64位cache不贡献RGB或alpha，包括mode2、identity/inverse Adjust、空块及edge padding；下层保持可见，Frame随后独立绘制。同DPI浓度、opaque及查表终端保留各自行为。完整隐藏准入、实际深度backing、重复准备、deferred Texture准入/解压、空块初始化、共享存储和工作量计数及取消均先于skip；null runtime cache也在完整准入后跳过。源bytes、外部cache extent/history、公开ABI及native schema不变。

静态依据为PaintMan ASM2918314/2918354–2918355/2918376/2918416–2918417的双owner load/producer vtable，925015–925024/946122–946148/947447–947460的owner DPI/depth/WH，924915–924930/794405–794425的null-matrix/base16/actual-DPI context，795749–795759的circle细分，942207–942300/942453–942487/697658–697678的正序材料/command及各自flush，967921–967942/789231–789235的null-matrix local raw8查询，以及950943–951025/949531–949547/949181–949198/948802–948830的精确selector与source1 wrapper。共享精确比较及raw XY证明见Temp高DPI节。

`paintman_cel_vector_print_dpi_contracts`在macOS arm64通过21645项CPU/QImage检查，十八项相关focused suite通过；覆盖双family、32/64、全部高DPI倍率、mode1..5/density0/1/50/100、同owner参数的匹配DPI对照、CEL/DGA、actual-DPI曲线、local gradient相位、raw/compressed1/32/64 Texture、下层General/null/隐藏cache、真实Frame输出、raw/负XY、无效DPI拒绝、八字节成本、解压前累计限制拒绝、隐藏坏材质及真实Texture/cache分配取消。实际QImage像素及无Frame缩放消费同prepared纸面；命令见英文合同。不执行原版、widget/printer、Windows或实体输入；有界NotPrint、LAYP-off及完整加载重建仍必需，其他比例沿下文完整DPI分派；原版动态cache历史独立。

## CEL Paint与Select高DPI打印缓存

Paint212/Select208打印准入actual cache32/64及owner DPI恰等于document的1、2、4、8倍，有限正binary64无epsilon。Normal2 LC/Face证书仍严格：child WH/depth/DPI匹配owner，或depth0、owner DPI×16、尺寸全零或owner×16；child XY/typed position零、density100、mode1，exact Face22100001保留mode4例外。这些metadata等式是重建的有界证书，原版构造证据确认owner-relative DPI tuple。不导入LightTable的宽松metadata或Paint212参考源专用density100覆盖。 打印入口独立于直接图像和参考源的准入检查这些child metadata，包括隐藏child和null runtime cache。

私有cache保留owner WH、actual32/64、owner DPI、base16及origin0；null matrix使材料按cache-local raw8查询，gradient坐标、Texture transform及嵌入图DPI不改。逆ordinary child、正序LC/全部Face、每child一次flush与一次owner resolve保留既有WORD精度及收窄。Layer/Plane临时carrier及Raster DPI匹配actual cache；仅外层见2/4/8比例，source1 wrapper使全部owner mode/浓度的彩色cache跳过，不消费cache Adjust、不执行mode2 opaque或补白，下层及Frame后置pass独立。

完整隐藏ownership/数值/材料准入和实际深度成本先于null或scaled终端。Face-only eager Texture与混合LC/Face deferred recipe保留各自query/resource证书；前序owner、owner-sized backing、材料snapshot、重复准备、metadata及全部空逻辑块/padding共享累计账本。真实嵌入图或cache分配取消拒绝完整结果，源bytes、外部extent/history、公开ABI及native格式不改。

静态依据为PaintMan ASM2918125–2918167/2918188–2918230的共享load/print/producer，925016–925024/925361–925363/946122–946148/947447–947460/951621–951644的owner helper DPI/depth/WH，920155–920174/920512–920531的native child ownerDPI×16构造，924914–924930/794426–794437/789231–789235的base16/null matrix，702187–702227的保存Texture transform，926840–926932的ordinary LC/Face producer，924721–924741的null gate及carrier terminal，以及951017–951024/951006–951013/950995–951002/949531–949534/949181–949185/948803–948830的精确2/4/8 selector和source1 gate。同DPI WORD及共享高DPI节提供浓度、flush、精确比较及纸面证明。

`paintman_cel_paint_print_dpi_contracts`在macOS arm64通过15625项CPU/QImage检查，共十八项focused通过；覆盖双owner、32/64、三倍率、六alias、mode1..5/density0/1/50/100、同owner参数匹配DPI对照、actual-DPI curve、严格/native-zero child tuple、局部identity/inverse Adjust、下层General/null/隐藏cache、Frame-only完整像素对照、CEL/DGA、raw/负XY、local gradient及eager/deferred两路径的raw/compressed1/32/64 Texture。测试核对提前解码纹理前的八字节缓存计数，覆盖分配 32 位源图、有墨及空白缓存时取消的情况。Limits、隐藏坏材料/数值、无效DPI拒绝、QImage像素/无Frame缩放保持完整失败和输出行为；命令见英文合同。不执行原版、widget/printer、Windows或实体输入；有界NotPrint、LAYP-off、有界normal2/关闭minimum-width与style和完整加载重建仍必需，其他比例沿下文完整DPI分派；原版动态cache历史独立。

## CEL 矢量缓存完整DPI分派

既有Line/Vert-Line/Temp/Paint/Select/Ruler/Shape打印证书准入通过完整cache-context、graph、材料及资源检查的有限正owner DPI，actual cache仍32/64，document DPI仍1…9600。私有cache始终保留owner WH/depth/DPI、base16及origin0；Paint/Select child metadata仍匹配owner或native depth0/DPI×16 tuple，normal1/normal2及fresh-load政策不改。

设S=owner/cache DPI，T=document DPI，原版60D550精确比较：S==T返回0；S==T×2/4/8返回−1/−2/−3；S==T×16/32返回−4/−5；其他S>T返回−99；S×2/4/8==T返回+1/+2/+3；其他S<T返回+99。63E860只分派−3…0；0消费彩色cache，−1/−2/−3的source1 wrapper跳过32/64，其余selector直接不写入。没有从原版default路径推断“返回0状态”。

同DPI相邻一个ULP进入default，2/4/8倍的相邻值也进default。全部非同DPI彩色cache均保持下层和Frame独立，包括mode2、分配的Adjust、空块和edge padding；按精确分派执行，不做彩色重采样。General source1位图wrapper及其准入比例独立。

Default仍在完整cache准备之后：隐藏坏图/数值/材料、eager/deferred Texture准入和解码、实际深度完整backing、重复准备、metadata、空块初始化、累计存储和工作量计数及取消顺序不改；null cache也先完整准入。有限正DPI不保证成功，base16 curve step转int前仍须1…INT_MAX：DPI1.984375得step1，紧邻下方binary64值step0拒绝；DPI4261412864得step2147483648拒绝。这仅是step边界，其他坐标/graph/资源检查仍适用。源bytes、外部cache/history、公开ABI及native schema不改。

静态依据为PaintMan ASM868643–868760的60D550完整x87 ordered比较，950961–950992/951037–951040的63E860 unsigned add3/cmp3表及default析构返回无写入，949531–949534/949181–949185/948803–948830的source1 wrapper，923188–923212/924721–924741的各family cache出口，以及794416–794425的actual-offscreen-DPI curve step。各family的owner空间、材料及完整加载证明见前文。

`paintman_cel_vector_print_dpi_default_contracts`在macOS arm64通过65810项CPU/QImage检查，共二十四项focused通过；覆盖七family、32/64、倒数/非幂比例、16/32/64倍、同DPI及2/8倍相邻binary64、最小curve-step边界、mode1..5/density0/1/50/100、相同owner参数的同DPI对照、局部identity/inverse、下层/null/隐藏cache、Frame-only完整图对照、raw/负placement、CEL/DGA、实际深度成本、隐藏坏图/材料、解码前存储拒绝及真实Texture/cache分配取消。QImage像素及无Frame缩放消费同一完整纸面；命令见英文合同。有界NotPrint、LAYP-off及全部family/child/材料证书仍必需；不执行原版、widget/printer、Windows或实体输入，原版动态cache历史与其他consumer独立。

## General LAYP打印会话

```cpp
auto paper = retas::render_cel_text_print_image(data,
    retas::CelPrintTextFonts::None,
    retas::CelPrintPlaneMode::LayerPalette, {});
auto image = paintman::cel_print_image(data, settings, {},
    retas::CelPrintPlaneMode::LayerPalette);
```

CelPrintPlaneMode::LayerPalette显式选择原版General LAYP路径；旧CPU/QImage overload保留Color，child mode4不自动启用LAYP。新增overload保留旧symbol及布局，要求显式参数；会话不是持久打印设置。准入canonical General、普通Text/Indication、Frame、安全Adjust、下文[Line/Vert/Temp分派](#line和temp的layp打印分派)及[Paint/Select/Ruler/Shape选择](#矢量layp选择与raster转换)；其他owner/child域在core返回nullopt，显式QImage抛错。QImage须有界NotPrint且不回退彩色Preview。General-only不初始化字体，关闭字体能力时也可用；参与的非空Text仍须显式Qt provider。

General仅绘制data.current_layer及该owner.current_plane的可见mode4 child，忽略owner可见性。任意负current owner index不选General；非法非负owner index或活动General的非法current child按有界输入拒绝，不能把原版getter返回null后的解引用解释为空白。全部General metadata/backing仍认证，含inactive/hidden sibling。Raw owner XY定位source；owner尺寸/DPI、typed位置、child XY/浓度与fixed RGB不选样本，child Common DPI须与actual Raster metadata一致且有限正。

只有child DPI精确等于document才进入63EA00→63DF20，其他比例一律skip，包括source1的2/4/8倍。相同DPI下，source1/8/24/32走64D940，64走64EE80，2/16默认不写。D=rtMulDiv(255,owner.opacity,100)，浓度0/1/50/100对应D0/3/127/255；owner mode2不强制100。BYTE g=a*(D+1)>>8，WORD g=As16*(257*D+1)>>24，先保留WORD alpha；child mode5不eligible，灰叶不消费RGB表，完整saved栈Adjust规划仍执行。

fresh A0目标的每个present sample写(g,g,g,A255)，sourceA0或density0也如此；missing tile跳过，因此missing纸面白、present零alpha黑。目标A255不变；部分alpha时RGB=max(0,oldRGB-floor((255-g)*(255-oldA)/255))，随后A255。BYTE128/owner50灰64，WORD32768或32896灰63；WORD32768/owner1灰1，BYTE128则2。红色50% Text glyph在owner50 General上方时，BYTE128得(160,33,33)，WORD32768得(159,32,32)。Text/Indication仍绘制所有可见彩色child而不受active选择影响；Frame保留独立正序visibility/postpass，灰样本到faint Frame时已opaque。

读取按物理fragment定义：每个target256 block与平移source256 block求交，重新设置actual-format cursor。Fragment内source1/8/24/32读cursor+3、每列+4、每行实际stride；64读cursor+6的little-endian WORD、每列+8。1/8/24/32/64的stride为32/256/768/1024/2048，起点X offset为floor(x/8)、x、3x、4x、8x。低深度可读owned跨行/padding并保留这些值。ownerX1/sourceW300/pageW301时，输出x255读tile[1019]，x256对1/8/24/32分别重设为[34]/[258]/[768]/[1023]，x257再起下一source tile。

全部native源读取必须在owned physical tile内。从(0,0)开始，1/8/24在width256时最大height为225/253/255，height256时最大width为8/64/192；32/64完整256²安全。越整个payload在该fragment写target前抛错，不改成普通mask、补0或skip。即使density0或目标A255也先严格认证，因为native先读源；不宣称原版unsafe访问有确定结果。Missing和default depth/DPI没有该读取。

Canonical Save执行[原生逻辑Optimize](../native-storage-contract.md)：逻辑空tile可被删除，幸存tile完整保留物理padding。LAYP消费实际live或重开的tile拓扑，不为逻辑外padding保留已经删除的tile。

Source/target、metadata、裁剪访问、Adjust、字体及Frame仍共享存储和工作量计数；灰度准备与公开发布前检查stop，包含其他路径全部skip后最后纸面tile分配。失败不返回图像，源bytes、共享backing及history不变。QImage无Frame时先opaque后缩放，有Frame时按最终尺寸画1px线。不改UI控件、持久设置或printer状态。

静态依据为PaintMan ASM16653–16665/173585–173592/171277–171293/117093–117099的FILE_PRINT到448720且不清LAYP，196048–196075/197032–197064的palette+1DC及child mode4，116375–116407的零packet（+2C0允许全局LAYP分支），918517–918563的General active gate，951170–951211/950334–950376的visibility/DPI/depth，950224–950267的浓度/fixed RGB packet，977387–977518/979512–979649的灰叶，919150–919189的普通Text和116655–116667的Frame。SDK cursor/fragment见rcwCmn ASM151963–151990/154596–154612/157411–157429/158867–158886/161244–161263及145130–145208/145268–145319。零print packet本身不关闭应用LAYP palette。

`paintman_cel_general_layp_print_contracts`在macOS arm64通过22755项CPU/QImage检查，共二十七项focused通过；覆盖七深度、浓度/mode/visibility、BYTE/WORD字面算术、活动owner/child、有限正DPI全部分支、mode4与默认Color、inverse、padding和source/target block重置、负clip、严格payload端点/拒绝、CEL/DGA、实际字体彩色/部分alpha组合、Frame、QImage/缩放、隐藏坏storage、数值/index、累计限制及真实分配取消。关闭字体能力adapter通过43项检查，同时覆盖全部证书内显式LAYP family会话和既有Color cache fallback；命令见英文合同。不执行原版、widget/printer、Windows、数位笔或鼠标；证书外LAYP child producer及原版unsafe内存/runtime结果仍独立。

## Line和Temp的LAYP打印分派

```cpp
auto paper = retas::render_cel_text_print_image(data,
    retas::CelPrintTextFonts::None,
    retas::CelPrintPlaneMode::LayerPalette, {});
```

显式LayerPalette会话还准入普通Line22100000、Vert-Line24400000与Temp20000200的既有actual32/64打印证书：普通Line/Vert保留exact Vert child，Temp保留四个Pure/Vert alias。域外core返回nullopt，显式QImage拒绝。默认overload及显式Color保留彩色打印。会话可混合General、普通Text/Indication、Frame和安全Adjust，QImage要求有界NotPrint。

原版62D940先检查global LAYP，再读owner cache和draw packet。LAYP开启时，Line/Vert直接返回；Temp豁免后进入普通cache+70终端。分支不读取活动owner/child、child mode、owner visibility、density或packet+2C。因此Line/Vert即使有实际墨迹、owner mode2、density100或inverse表也不写像素；Temp即使非活动owner、隐藏mode4活动child或current_plane无效，仍用LC彩色cache。会话仍认证document index；活动General另循自身灰度选择合同。

重建的fresh-load政策先完整decode/认证saved graph，计入source和重复准备，生成实际Raster8/32/64 cache并补齐透明白物理块，再省略普通Line/Vert最终转移。完整准备属于重建准入政策，与原版draw方法立即返回分开。隐藏和null-cache图仍完整核验ownership/数值；child visibility控制cache生成，owner visibility不控制。省略转移不消费已绑定RGB表，但完整saved栈Adjust规划仍运行。

Temp原样使用私有normal1 producer与Color终端，保留逆LC/child、LC材料、WORD合成及其私有A0 RGB发布。Owner XY与density/mode在local cache之后单次应用；mode2强制opaque100，并单次消费resolved Adjust。蓝色WORD A32768/owner50得alpha63与纸色(192,192,255)，BYTE A128则alpha64与(191,191,255)。Latent black WORD A0在opaque下可为黑，与inverse映射下的fresh白A0不同。Temp carrier始终使用Color终端，General活动mode4 alpha灰叶独立。

所有有限正owner DPI仍须通过既有有界context/geometry证书。Line/Vert在每个准入DPI均省略转移，不进入外层selector；Temp非同DPI32/64 cache完整准备后按Color相同selector/default skip，包括opaque不补白。八字节WORD、隐藏backing/padding、前序owner成本、存储和工作量计数和真实分配取消仍累计。最后空cache块分配后的stop也拒绝私有准备，即使Line最终不转移。Source archive、共享backing、external cache extent与history不变；不新增public symbol、布局、持久格式、UI控件或printer状态。无参与Text的General/Line/Temp图不初始化字体，关闭字体能力的QImage也可用。

静态依据为PaintMan ASM923172–923212的62D940 global/family/cache/arg8分派，902137–902151/907341–907394/2918089/2918277的factory和vtable，116375–116407的print arg8=0，924824–924850/794405–794425/922547–922558的actual-depth Temp生成，926840–926928/962833–962853/675593–675633的saved child/逆LC颜色，968182–968277的WORD normal1合成，947823–947938/948211–948268的普通typed终端及950951–951025的DPI wrapper。不从resolved矢量cache推定活动child灰度producer。

`paintman_cel_line_layp_print_contracts`在macOS arm64通过28854项CPU/QImage检查，覆盖Line/Vert相对实际Common墨迹和inverse opaque WORD的省略、Temp BYTE/WORD浓度及LC逆序、A0 RGB、选择独立性、child visibility、部分General灰度混合、DPI全部既有分支、CEL/DGA、隐藏/null坏图、数值/累计限制、实际mask/cache取消和QImage/缩放。General LAYP专项另覆盖两类实际Text/Indication字体混合；关闭字体能力adapter通过43项。二十七项focused通过，命令见英文合同。仅验证重建CPU/QImage，不执行原版、widget/printer、Windows或数位笔/鼠标；[Paint/Select/Ruler/Shape选择合同](#矢量layp选择与raster转换)定义其独立活动身份/RTTI门控；动态cache刷新历史仍独立。

## 矢量LAYP选择与Raster转换

```cpp
auto paper = retas::render_cel_text_print_image(data,
    retas::CelPrintTextFonts::None,
    retas::CelPrintPlaneMode::LayerPalette, {});
```

显式会话还准入Paint212/Select208既有六child与Ruler/Shape所有权companion证书，保留actual32/64及有限正DPI、geometry和材料界限。默认overload和显式Color仍用普通彩色终端；这四owner的LAYP另用共同活动选择门控，resolved owner cache不提供General灰度源。

原版62E720读取global LAYP及零print packet+2C后，比较document.current owner，再读current child.mode。非活动owner或活动child的mode非4直接返回；mode4将该child从CPlane转CRasterPlane，并在不检查结果的情况下调用63EA00。Pure/Vert/Face、Ruler及Shape child（含所有权companion）的完整RTTI base array均不含CRasterPlane；Vert内部Raster8、Shape多重继承或owner32/64 cache均不改变转型结果。

|证书内LayerPalette图的选择|重建行为|
|---|---|
|非活动owner，含任意负document current owner index|完整saved graph/cache准入与准备后省略转移，不访问current child|
|活动owner有有效非mode4 child|完整通过既有child证书/cache准备后省略转移|
|活动owner的current child为空、负值或越界|对原版不安全选择抛std::invalid_argument|
|活动owner有mode4矢量child|因原版Raster转型失败，在producer/cache-null gate前抛std::invalid_argument|
|矢量owner下存储真正Raster child|超出saved graph证书，core返回nullopt|

原版mode4失败早于child visibility、owner cache是否存在，以及cache终端的density、owner mode、DPI分派与RGB查表，因此隐藏child、null runtime cache、owner浓度0或非同DPI均不能把该输入解释为空白。显式QImage传播拒绝而不fallback Color。非活动选择仍须通过全部既有证书，例如Paint child mode2/3/5虽会被原版draw跳过，仍超出有界normal2 producer；非活动mode4 Face22100001或证书内Ruler/Shape child可完整准备后安全跳过。

安全分支按重建fresh-load政策完整准备normal2 cache、embedded材料及透明白物理块，再省略转移。隐藏/null完整ownership/数值准入、source/storage、重复准备、八字节WORD backing、前序owner成本和存储和工作量计数仍共享；真实Texture/cache分配取消及最后空块stop不返回私有候选。原版draw本身在读cache前直接返回，完整准备属于重建准入政策。省略发生在外层DPI selector/RGB查表前，opaque2或inverse Adjust不能封住下层General灰度；完整saved栈Adjust规划仍执行。Text/Indication彩色、Temp normal1彩色和Frame正序postpass独立。

Source bytes、共享backing、external cache extent及history不变。没有参与Text的General/矢量图在关闭字体能力时可经CPU和实际QImage消费；旧public签名/symbol/布局、原生格式、UI控件及持久设置保持兼容，下文family span属于新增overload。下文[NotPrint span](#notprint保留原始source索引)对保留owner维持这些选择规则；这些矢量owner下的真正Raster child仍超出saved graph证书，不推定原版unsafe内存和动态partial-cache结果。

静态依据为PaintMan ASM2918151/2918214/2918339/2918401的四个vtable+A8，116375–116407的零print packet/arg8=0，924667–924741的62E720选择/转型先于cache-null，947009–947032的unchecked current child getter，951169–951179的灰度方法receiver解引用，945674–945965的child factory，以及2957875–2957888/2957903–2957920/2957248–2957260/2957334–2957352/2957414–2957435的完整RTTI base array。

`paintman_cel_vector_layp_print_contracts`在macOS arm64通过11106项CPU/QImage检查，覆盖四owner/两depth、实际Color/Texture对照、全部owner mode/浓度、活动/非活动和无效选择、全部准入child/companion的RTTI拒绝、hidden/null/DPI先后、严格Paint metadata、空owner、真正Raster域外、CEL/DGA、隐藏/材料完整准入、实际cache/Texture及最后空块取消、累计限制、下层General灰度、Frame和QImage/缩放。General专项22755另覆盖两类真实Text/Indication混合全部七矢量family；关闭字体adapter43项，二十七项focused通过，命令见英文合同。未执行原版、widget/printer、Windows或实体数位笔/鼠标。

## NotPrint保留原始source索引

```cpp
// 需要 <array> 与 retas/cel_text_print.hpp。
const std::array excluded{std::uint32_t{0x40001000}};
auto paper = retas::render_cel_text_print_image(data,
    retas::CelPrintTextFonts::None, retas::CelPrintPlaneMode::Color,
    excluded, {});
```

五参数overload借用完整32位owner family span至调用返回，Color 和 LayerPalette 检查条目数是否可表示。旧overload保留symbol并传空span。QImage设置adapter直接转发CelPrintSettings.excluded_families。不改UI控件、持久设置布局或原生文档格式。

Membership精确匹配原primary owner的完整family，排除全部同family owner，child ID不影响owner。Line221/Vert244、Text40000800/Indication48040800分别独立；重复、顺序和未知项遵循集合语义，空列表保留默认路线。排除全部可绘owner仍返回document尺寸/DPI的opaque白纸。

Source数组和current index保留，先对原完整saved栈准备Adjust，包括被排除owner。排除Adjust不删除其预绑定RGB效果；被排除nonAdjust仍消费pending one-shot restore：[GeneralBlue, excludedTextOrFrame, scopedInverseAdjust]保留蓝，而[GeneralBlue, globalInverseAdjust]排除Adjust仍为黄。先删除图层再绑定会改变这两个结果。

内容按原逆序、Frame按原正序处理，只省略被排除输出；保留owner继续遵循print可见性/child规则及owner2/4不停栈。被排除General按metadata-only inactive处理，不访问其活动child或物理灰叶；被排除证书内vector仍完整graph/材料/cache准入和实际cache生成，再省略transfer，也不执行LAYP活动child/RTTI检查。既有producer证书仍适用，排除不能放宽不支持的Paint child metadata。被排除可见Text/Indication仍decode有界payload，不创建字体/mask；非空Text另检查owner数值，空或NUL-leading Text保留既有早返。被排除Frame保留child24-byte framing检查，不生成geometry/segments；仅保留可见Frame计算数值geometry证书。

全部Frame被排除时plan实际为空，QImage采用先opaque后缩放；保留Frame仍在未finish内容缩放后按最终尺寸画1px线。未知family不再把证书内打印切换到Preview；core字体可用时，非空NotPrint保留的Text仍用真实Qt producer。关闭字体的Color在仍有Text/Indication时保留legacy显示cache fallback；非空列表排除全部Text family后可用None core。显式LayerPalette始终使用认证路线或拒绝；其他source域保留既有Color fallback，准入后的producer错误传播。

Membership分配前计入span输入字节、每原owner一字节及owner_count*entry_count最坏比较量，与source/cache/字体/Frame/QImage共同核算存储和工作量；每owner查询检查stop，空span不增加成本。被排除vector仍完整隐藏/null准入及真实WORD/cache分配取消；坏General backing、可见Text payload或完整Adjust framing仍拒绝。失败不返回图像，源bytes、共享backing、runtime与history不变。

原版448620非空列表只读首项，遇不匹配owner后不推进列表，也不到达终止/abort检查。配对PE VA448698字节为3b c1 74 5d 47 eb f9；已证终止域只有primary为空、列表为空或全部owner匹配首项。std::find有界membership是项目明确现代安全修复，不宣称原版具有重复/未知/完整列表正常语义。静态依据为PaintMan ASM116015–116104的primary pointer/完整family/循环，891540–891544的family getter，91883–91960/92032–92073/93386–93400的设置，116249–116261/116374–116407/116655–116667的snapshot/逆序内容/正序Frame，103402–103446/103654–103668/114206–114210的全栈预绑定，以及948048–948051/2916883/891369的terminal表/Adjust空draw。

`paintman_cel_notprint_contracts`在macOS arm64通过4289项CPU/QImage检查，二十七项focused print/cache/font/Preview通过。覆盖全部认证family/两vector depth、owner与child ID、同family组、重复/未知/重排列表、旧overload、owner2/4完整遍历、两条Adjust作用域字面量、原LAYP索引、排除不安全选择/灰读、无预存cache的真实Text/Indication、None字体、实际QImage/Frame缩放、全白结果、列表/查询预算、被排除坏图及真实membership/WORD-cache取消。关闭字体adapter43项另覆盖被排除非空Text和保留legacy Color cache。不构造widget/printer，不执行原版、Windows或实体输入；英文列示的named print构建另加paintman_cel_notprint_contracts及相应focused CTest，不代表release矩阵。

## LightTable Text参考源

[灯箱CPU合同](light-table-render-contract.zh.md#普通text参考源)现提供prepare_light_table_source(data, mode, LightTableTextFonts::Qt, stop)，为普通Text/Indication部分浓度和mixed child DPI私有重建正placement mask；旧双参数None路线保留原cache准入。隐藏/Only过滤及空Text不初始化字体，可见非空density0/离页Text仍验证字体，源和显示cache不变。

此consumer保留LightTable根single-owner/saved-child copy决定及raw/straight归一化，不执行BG finish。Glyph→leader仍取owner浓度，row/set浓度及Color/Monotone/Halftone后置于实际row/cache内核。累计账本包含source/filtered元数据、result/scratch及私有字体/mask工作；General及Adjust保留profile，vector helper依各bounded source证书准入。既有model默认保留None路线，自动model/UI选择独立；同显式profile另接[有界Ruler32/64 cache](light-table-render-contract.zh.md#ruler参考缓存)，共享计费、完整graph准入、fresh白A0和消费既有root-copy（含A0复制）的typed终端；Ruler仍不计root count，cache单次查表，整篇source末尾才决定straight。旧None/model/UI默认不变。同profile另接[有界Shape32/64 cache](light-table-render-contract.zh.md#shape参考缓存)，沿用Line/首Face normal2证书和共享deferred材料准入；Shape即使空/null也计root count，仅sole renderable owner加单saved child才copy。Cache Adjust、source finish与row浓度仍独立；Shape九项focused通过，含6297专项source/row checks。[有界Temp source](light-table-render-contract.zh.md#temp参考源重绘)另重绘document-sized normal1 temporary，raw owner XY进入几何，保留LC材料、共享计费与root copy，小owner范围不裁它；原版direct redraw无null gate，缺carrier安全拒绝。它不同于print cache消费，AA2 quality可按下文显式选择；十一项focused通过，含12435专项Temp source/row checks。[普通Line/Vert-Line](light-table-render-contract.zh.md#普通line参考源重绘)亦接同target-sized normal1 source，四Pure/Vert alias及LC材料，不使用Common/Raster8 display cache；root copy、Adjust与row浓度仍独立。十二项focused通过，含24840专项Line source/row checks。[Paint/Select](light-table-render-contract.zh.md#paint与select参考源重绘)亦走normal1 target重绘，逆LC、正序全部Face直接under-alpha合成，Face-only/mixed Texture统一deferred准备；effective density0..100/modes1..5、共享资源、child visibility、root copy与后置row仍独立；十三项focused通过，含9473专项Paint source/row checks。[Quality重载](light-table-render-contract.zh.md#显式直接矢量质量)为直接Line/Temp/Paint/Select选择Normal1/AA2；旧overload仍Normal1，Ruler/Shape cache不改。两quality的Paint材料都deferred；十三项focused通过，含4701 quality及两quality关闭字体source检查。PreviewOptions加字段，C++ consumer必须重编，native schema不改。共享[矢量owner终端](light-table-render-contract.zh.md#矢量参考owner浓度与mode)准入effective density0..100及数值mode1..5：owner2局部强制opaque100，其余按fresh child-mode1 normal转移；global copy/straight、Paint212 density100覆盖、density0完整准入和后置row浓度仍独立。[直接矢量owner64 profile](light-table-render-contract.zh.md#depth64直接参考owner)在document DPI准入Line/Vert-Line/Temp/Paint/Select32/64，两quality都重绘actual target32，材料、成本和外层终端不变；Ruler/Shape使用下文独立actual-depth WORD cache；Direct-owner mixed DPI沿所链接几何/材料证书。[既有WORD参考缓存](light-table-render-contract.zh.md#depth64既有参考缓存)另准入Ruler/Shape32/64，actual-depth normal2 cache resolve后单次typed→32；WORD A32768在owner50为A63，八字节tile、完整隐藏/deferred准入、fresh白A0、root copy/straight及后置row仍共享；[平移Paint/Select source](light-table-render-contract.zh.md#平移paint与select的材料查询)在非零XY使用global gradient query及原版Texture inverse次序，独立于stored Ruler/Shape cache定位；两owner depth/quality仍共享准入及后置row浓度；没有LightTable CLI；Ruler新增八项focused通过，含12471专项source/row checks。既有Text扩展曾九项focused通过，含Text LightTable221554专项及显式关闭能力source分支；命令、计数与未验证边界见链接合同。

## 剩余消费者与验证

[Raster Export](raster-export-contract.zh.md)已为普通Text/Indication接通独立原版`642010` terminal，覆盖owner部分浓度、mixed child DPI、空Text指示线及透明覆盖。其显式Qt选项共享字体生成，但独立建立两张mask，不消费本显示缓存。[普通Text/Indication Layer Convert](layer-plane-workflow-contract.zh.md)已接target-DPI双mask，以density100/mode0直接写32/64位目标；Plane Convert原版门控保留，其他owner下Text仍不支持。两类原生mask路径均不消费本显示缓存；明确准入owner/child域之外的print混合图仍在范围外；部分浓度或image-only graph须符合原生整篇准入。既有 UI Text 行为不变，见[工具合同](light-table-text-tools-contract.zh.md)。

本次LAYP变更在macOS arm64通过五项focused：Text Plane View9331、Text View DPI8778、Text Density9314、Text Display Properties86367及Preview6425 checks。新增专项覆盖独立彩色浓度字面量、非active/不同mode的child、owner/child逆序、隐藏及owner2/4停止、General灰度mask对照、mixed-DPI负放置、tile256 damage、实际字体、空Text、cache fingerprint/backing/work上限及旧scene寿命。不运行原版、UI、Windows或实体输入。构建和CTest命令见英文合同。此前macOS arm64十二项focused通过：Text View DPI8778、Text Image DPI49319、Text Density9314、Text Owner DPI49243、Text Display Properties86367、字体22142、不可用分支2、Text Layer Conversion229、Text Raster Export67、Preview6425、RETAS Resource95、Native Line Output1747 checks。View-DPI专项覆盖bitmap较小/较大双裁剪、负origin、target256 source offset及子区一致、浓度0/50/100、空Text、浮动helper明确拒绝、两owner和q0.5/2的真实字形、owner相位及scene寿命。Image-DPI专项覆盖四种child比例和两种owner、target-DPI字形尺寸、绝对几何、owner相位/负半值截断、leader笔宽/union裁剪、默认provider隔离、mixed/ordinary候选原子失败和取消、保存resource及真实32/16位CLI PNG。浓度专项覆盖BYTE/WORD舍入和交叠字面量、可见child/owner顺序、隐藏及零child计数、Preview快照寿命/栈门控、域外混合图拒绝、backing校验、累计元数据限制、实际字体浓度后改、resource/CEL预览准备及真实32/16位PNG CLI。Owner-DPI专项比较两种owner的负origin、字形/指示线、core32/64/pixel/Preview、cache后改、CEL元数据及真实32/16位PNG CLI；无效owner DPI及原prepare方法中的mixed child DPI仍明确拒绝。显示属性专项检查字面白色/彩色字形、透明洞、共同属性后改、owner-mode栈停止、活动Adjust、旧缓存隔离、彩色LAYP view及真实32/16位CLI PNG。专项覆盖 CPU 字形、字面颜色、负原点、字符串边界、半值字号、指示线布局、隐藏目标、缓存失效、原子失败/取消、application 生命周期、独立进程启动与真实32/64位 CLI PNG。不可用分支通过不带私有 Qt capability 定义的直接编译验证，未另跑完整无Qt配置。不运行原版、UI交互、Windows、真实数位笔或鼠标控制。公开 C++ 缓存布局变化要求 consumer 重编，CEL/DGA schema 不变。

[Stored LightTable cache DPI分派](light-table-render-contract.zh.md#stored参考缓存dpi分派)在既有producer证书内按Ruler/Shape32/64实际owner WH/depth/DPI完整准备，再省略全部非同DPI RGBA转移；完整资源/取消、global copy、Shape/Ruler root count区别、全source straight及后置row独立，None/model及direct-vector重绘证书仍独立。

[Line/Vert/Temp mixed-DPI LightTable重绘](light-table-render-contract.zh.md#line和temp参考源dpi重绘)沿target-sized32几何、逐步owner/target比例、native NULL或affine转换及缩放raw XY；saved LC材料/profile、完整隐藏准入、共享资源/取消和scalar/Adjust/root/row顺序保留，generic/display/print准入独立，Paint/Select沿下文独立材料证书。

[Paint/Select mixed-DPI LightTable重绘](light-table-render-contract.zh.md#paint与select参考源dpi重绘)与Line/Temp共享target32几何比例，global材料query即使zeroXY也保留原版逐步倒数；非零XY Texture沿固定1/16 context inverse再材料inverse。完整隐藏/deferred/query/resource准入、取消及scalar/Adjust/root/row顺序保留，None/model、generic/display/print和stored Shape consumer仍独立。
