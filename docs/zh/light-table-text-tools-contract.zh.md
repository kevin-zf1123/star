# 灯箱移动与文本工具

`LTMV` 编辑 Canvas 所属的 LightTable 管理器；`TEXT` 编辑文档中的文字对象，或把字形烘焙到光栅。两个工具均有生产 action、快捷键路由和独立 Canvas handler。英文权威合同见[Light-table movement and text tools](../light-table-text-tools-contract.md)。

## 所有权与发布

|工具|实时状态|接受结果|历史与持久化|
|---|---|---|---|
|LTMV|管理器 revision、项目 ID、视图及覆盖层|项目位置/缩放/角度、独立集合对齐点、视图补偿|灯箱设置；CEL 内容、dirty 和 Undo/Redo 不变|
|TEXT Operation 0|编辑器中的临时文字层|选中光栅的像素|一条光栅事务；CEL/DGA 保存像素|
|TEXT Operation 1|临时 `0x40000800` 层|可编辑 `0x40000004` 文字平面|一条结构事务；CEL/DGA 保存参数|
|TEXT Operation 2|临时 `0x48040800` 层|可编辑指示文字平面|一条结构事务；CEL/DGA 保存参数|
|已有 TEXT|独占文档的参数预览|文字参数及显示名|一条 typed text 事务；锚点移动复用该历史类型|

`Document::begin_text_preview(owner)` 为所属 Canvas 占用文档。历史、保存及其他独占会话必须先结算该预览。取消恢复所属文字参数或删除临时层，恢复集合选择、释放占用并刷新共享视图。内部 dialog 拒绝经队列发送，避免同步信号在清理中途销毁 Canvas。清理后的刷新回调可以销毁视图或开启新手势。

创建事务拥有最终历史；编辑器内的实时变化不建立内部历史。取消及零长度指示线保持既有 Undo/Redo 与保存状态。Typed replay 按 layer/plane 身份定位，仅交换参数及显示名，并使派生缓存失效，保留无关层与属性。

## LTMV 交互

单选使用真实变换四边形，多选使用其联合边界；零选择捕获整个集合，包括隐藏或零浓度项目。内部拖动平移，四角手柄等比缩放，外围八个手柄旋转，对齐手柄改变独立集合 pivot。集合对齐点加到文档中心后用于手柄及辅助线，不叠加到项目渲染位置。

Shift 平移保留向量长度并吸附 45 度方向。缩放比为 `(current.x-center.x)/(start.x-center.x)`，要求正有限值；越过 pivot 取消。所选项目最终整数 scale 限制到 `[5,1600]`；零选择按 `[0.1,10]` 限制视图缩放，并把倒数作用到项目。旋转先把两个 atan2 转整数度再作差；Shift 减去对 45 的有符号余数。项目角度 setter 越过 `[-180,180]` 时只修正一次 360。

零选择平移使项目逆着指针移动，并补偿视口；组旋转对项目施加反向角差、推进视图方向。方向键以文档 DPI 下 0.1 cm 移动所选项目及对齐点；无选择时反向移动项目，并按舍入后的屏幕位移滚动视图。`ShowGuideLine` 默认开启，仅控制 pivot 的两条辅助线。

重建在覆盖层预览，左键释放时检查管理器 revision、文档身份/generation、视口尺寸和变换，准备完整项目集合后一次发布。Escape、焦点/捕获丢失、视图变化或 stale 目标取消；右键释放不消耗左键手势。模型分配先于视图补偿和同步通知完成。

这是重建的安全事务策略：原版平移和直接对齐会实时写管理器。完整原版 ASM 的公共命中函数只证明移动/拒绝；缩放与旋转 worker 存在，但其公共鼠标手柄可达性未闭合。重建为已恢复的变换数学提供显式手柄。

## TEXT 参数与输入

选项面板提供 Operation（默认 0）及 DirectionText（默认关闭）。DirectionText 表示附加指示线。普通放置在按下点打开编辑器；指示线等待非零释放，以释放点为层原点，正文锚点初值 `(0,0)`，线锚点为局部像素 `press-release`。Shift 将端点约束到 45 度方向。

编辑器提供文字、字体、point 字号、正文/指示线颜色及线开关。正文拖动正文锚点，端点拖动线锚点，线段拖动两者；无移动点击打开已有对象编辑器。命中宽度和手柄图形采用 Qt 交互策略。

Operation 0 要求可见、已解码、canonical 的选中光栅，支持 1/2/8/16/24/32/64 位。原版公共 query 在新建前有光栅门禁；worker 的 editable fallback 不表示任意非光栅点击均可新建。Operation 1/2 可无光栅目标创建文字。重建还在插入临时层前拒绝 busy 目标及不支持的存储。

Qt 适配器以整数 DPI 把 point 字号换算成像素，渲染二值字形。原生 COLORREF 的低字节是 R，其次 G、B，高字节仍原样保存。普通烘焙在低于 32 位时写黑色 coverage，在 32/64 位覆盖字形像素。Opacity mode4 在 32/64 位保留目标 RGB，把 `(4897*R+9611*G+1876*B)>>14` 写入 alpha；1/2/8 位清字形 coverage，16/24 位写黑。字形/线以外的背景保持。该文字渲染路径不按现有选区裁剪。

## 原生数据与派生字形

`decode_text_parameters(span)` 和 `encode_text_parameters(parameters)` 处理两个大端 u16 长度的原始字符串，以及八个 32 位字段：字号、正文色、线色、有符号线开关、正文 X/Y、线 X/Y，最后保留未知 suffix。Codec 不修改原始字符串、完整颜色字、非零有符号 flag 与 suffix。UI 对编辑后的文字使用仓库 CP936 适配器；无法表示的编辑在发布前失败。未编辑字段保留原始字节，新多行编辑保存 CR 换行。

`Plane::runtime_text_cache` 与 `Plane::raster` 分离，持有不可变字形。缓存匹配完整 specific 与原始尺寸/DPI；字形本身采用文档 DPI，使 Canvas、导出和灯箱合成共用像素坐标。既有 UI adapter 在文字尺寸为零时借用 owner/page 几何，原始元数据不变。独立[核心字体后端](text-font-backend-contract.zh.md)按实测原生几何保留局部缓存原点，包括负锚点。UI 载入和 Canvas refresh 重建失效缓存。缓存、预览占用与 typed history 均不进入 CEL/DGA。UI 保存重开恢复文字语义并建立干净、空历史文档；烘焙像素不能恢复可编辑文字。

Qt 适配器在绘制前检查缓存尺寸，将每轴向上补齐到 256 像素图块边界后统计字形所占像素。总量按[资源核算](resource-accounting-contract.zh.md)检查。该适配器当前支持 1 至 4,096 磅的字号，换算结果至多为 8,192 像素。原生字符串的长度字段为 16 位。

## 行为检查与证据边界

macOS arm64 上 PaintMan 与列明的 15 个测试目标构建成功，15 个 focused CTest suite 全部通过。这些检查运行重建程序，未执行原版 PaintMan。构建及 focused CTest 的完整命令见英文合同。文字测试覆盖生产选项、三个输出分支、七深及 AlphaOnly、实际字形、原生字段顺序、取消、typed replay、共享视图像素回滚、回调销毁、预览占用、零尺寸、资源界限与保存重开；灯箱测试覆盖生产路由、目标集合、X 比值缩放、旋转、直接对齐、视图补偿、stale/取消、设置持久化及 CEL 负向不变量。

本节覆盖透光台移动和文字工具。Qt 字体替换/字形像素、原版 XOR/光标外观、精确 scroll clamp、x87 舍入不属于原版运行一致声明。可选[核心字体后端](text-font-backend-contract.zh.md)已为普通child=document DPI、owner density0..100 Text/Indication 接通 core合成、preview及显式CLI render；[Raster Export](raster-export-contract.zh.md)另已接普通Text/Indication双mask、owner部分浓度及mixed child DPI；[普通Text图层转换](layer-plane-workflow-contract.zh.md)已另接target-DPI、density100/mode0终端；普通静态缓存已忽略child浓度/mode/固定色及通用Adjust RGB，Preview保留owner2/4下层停止；有限正owner DPI可与document不同且不改变文字像素，Preview仅规范化临时静态cache carrier；owner部分浓度已对准入整篇image graph接通独立glyph/leader、32/64 alpha和原版saved-child计数/finish；独立prepare_image现已为普通image/core/CLI及CEL缩略图接通mixed child DPI，绝对mask绑定raw owner XY；普通Preview已接独立零placement描述、bitmap/destination双裁剪及非零source offset；LAYP同样彩色绘制全部可见普通Text/Indication child，不受active身份及child mode限制，保留owner2/4栈停止；[CEL MotionCheck](sequence-playback-contract.zh.md)已接显式Qt provider私有重建正placement mask，支持部分浓度、mixed child DPI、BG/LightTable及live/lazy快照；[Text/General/Line打印图像](text-font-backend-contract.zh.md#纯text-cel打印图像)已接普通Text/Indication加canonical General raster depth/DPI分派、有界NotPrint、隐藏owner、Text零placement/General rawXY、opaque/white-key及白纸raw像素，并进入实际QImage入口；同一consumer另准入owner32/64/同DPI普通Line/Vert-Line、全部exactVert、有界normal2 Common/Raster8 cache（WORD target按原生source8 skip保留fresh白A0）、单次外层浓度/XY及完整隐藏graph校验。原版print读取既有normal1/2 cache，本政策不认证原版AA选择；Temp32/64另接四个Pure/Vert alias的独立actual-depth normal1 LC材质cache，无ordinary-cache归一化；exact2/4/8倍owner DPI同样准备owner-space cache后沿scaled RGBA skip；安全Adjust owner另按完整栈为General RGBA及Line/Temp提供RGB表，Text/present mask/scaled/RGB24忽略；私有Line/Temp fresh-load cache保留每逻辑块透明白backing及padding，准入opaque带表transfer；原版动态partial-refresh历史仍独立；[LightTable Text源](light-table-render-contract.zh.md#普通text参考源)已另接显式Qt私有正placement mask、部分浓度/mixed child DPI、独立root copy/straight与后置row浓度，同一Qt LightTable profile另接Ruler32/64/同DPI/effective-density0..100-modes1..5的有界normal2 cache，fresh白A0与共享账本，Ruler不计root count但消费全局copy（含A0覆盖），单次Adjust后整篇决定straight，再后置row浓度；同profile另接Shape32/64及共享stored Line/首Face normal2准备与deferred材料，Shape空/null仍计root count，root copy、单次cache Adjust、source finish及后置row浓度保持独立；Temp32/64/同DPI/effective-density0..100-modes1..5另走document-sized normal1参考重绘，raw owner XY进入几何，共享计费及root copy，小owner尺寸不裁它，缺carrier安全拒绝；AA2质量可由显式source选项选择；普通Line/Vert-Line亦走target-sized normal1参考重绘，四Pure/Vert alias和saved LC材料独立于Common/Raster8 display cache；Paint/Select亦接有界normal1 target source，逆LC、正序全部Face直接under-alpha合成，Face-only材料也共享deferred准备；显式quality重载为直接Line/Temp/Paint/Select选择Normal1/AA2，旧overload和Ruler/Shape cache不变；PreviewOptions C++布局改变，consumer须重编；共享[矢量owner终端](light-table-render-contract.zh.md#矢量参考owner浓度与mode)准入这七类owner的effective density0..100/modes1..5：owner2局部强制opaque100，其余按child-mode1 normal；global copy/straight、density0完整准入、Paint212 density100覆盖及后置row独立；[直接owner64 profile](light-table-render-contract.zh.md#depth64直接参考owner)使Line/Vert-Line/Temp/Paint/Select32/64两quality都重绘actual target32，材料精度、共享成本及typed transfer取actual target；Ruler/Shape沿下文独立actual-depth cache政策；Direct-owner mixed DPI沿所链接几何/材料证书；[既有WORD参考缓存](light-table-render-contract.zh.md#depth64既有参考缓存)另准入Ruler/Shape32/64，actual-depth normal2 cache resolve后单次typed→32；WORD A32768在owner50为A63，八字节tile、完整隐藏/deferred准入、fresh白A0、root copy/straight及后置row仍共享；[平移Paint/Select source](light-table-render-contract.zh.md#平移paint与select的材料查询)在非零XY使用global gradient query及原版Texture inverse次序，独立于stored Ruler/Shape cache定位；两owner depth/quality仍共享准入及后置row浓度；其他owner profile仍按各证书准入；Paint/Select32/64同DPI另接六种LC/Face child及有界AA2材质cache，单次外层浓度/XY、隐藏完整准入和null跳过；全部mode在resolved cache单次查表，fresh-load每逻辑块透明白backing使opaque带表走present终端，原版动态刷新历史独立；Ruler32同DPI另接normal2缓存，按物理块重置Common材质、正序LC/circle继承，Line companion仅所有权/借用，fresh白A0块和单次外层owner/Adjust终端；Shape32同DPI另接normal2缓存，正序command按Line→Region首Face分别flush，companion仅所有权而不独立绘制，fresh白A0块后单次外层owner/Adjust终端；隐藏完整准入、延迟材质准备与累计storage/work共享前序owner账本；Frame Origin/Camera另接独立正序CPU/QImage后置pass，保留自身owner/child可见性、preference高byte颜色、opaque outline与shift8 alpha64 helper；content alpha保留到Frame及白纸finish，最终尺寸Qt输出保持Frame 1px，无Frame缩放保留原opaque像素；plan/遍历/adapter buffer共用账本；[Ruler/Shape WORD打印profile](text-font-backend-contract.zh.md#cel-ruler与shape的word打印缓存)亦准入owner32/64 actual-depth cache后转target32纸面，保留WORD浓度、八字节共享成本、单次Adjust及Frame前alpha；其他owner/child打印域、LAYP开启及其他owner下Text物化仍为独立消费者。Windows/FreeBSD、实体输入及原版 runtime golden 需要独立验证。灯箱 CPU 几何、源缓存与显式内部 64 位 profile 遵循[灯箱渲染合同](light-table-render-contract.zh.md)。公开 C++ 布局变化，消费者需重编；CEL/DGA/PFF schema 不变。

[Paint/Select WORD打印profile](text-font-backend-contract.zh.md#cel-paint与select的word打印缓存)另消费owner-sized actual32/64 normal2 cache，保留Paint212/Select208保存浓度、WORD每child flush及Texture解压前八字节预留，再转target32纸面；直接LightTable source仍为target32并保留自身owner预处理。

[Temp WORD打印cache](text-font-backend-contract.zh.md#cel-temp的word-normal1打印缓存)另消费owner-sized actual32/64 normal1 LC像素，私有WORD producer保留compose产生的A0 RGB供opaque/Adjust终端；direct LightTable target32及其他output发布政策仍独立，八字节backing共用Plain1x成本计划。

[Line/Vert WORD打印分派](text-font-backend-contract.zh.md#cel-line与vert-line的word缓存分派)有独立actual64 fresh-cache证书：真实Raster8 mask沿target64 default skip保留白/A0，再进入normal或opaque/Adjust终端；完整准备及八字节计费保留，普通display仍限32，direct LightTable另走target32 LC材料。

[Temp高DPI打印profile](text-font-backend-contract.zh.md#cel-temp高dpi打印缓存)先按actual owner DPI准备32/64 cache，再进入exact2/4/8倍scaled source-depth skip；mode2也保留下层，同DPI输出及direct LightTable重绘保留独立终端，完整准入/成本/取消仍先于skip。

[Line/Vert高DPI打印profile](text-font-backend-contract.zh.md#cel-line与vert-line高dpi打印缓存)使Raster8及正式cache32/64均按actual owner DPI准备，再沿外层exact2/4/8倍彩色cache skip，mode2也透出下层；同DPI终端、display及direct LightTable仍按独立profile，完整资源与取消保持有效。

[Ruler/Shape高DPI打印profile](text-font-backend-contract.zh.md#cel-ruler与shape高dpi打印缓存)按owner DPI完整准备实际owner-sized32/64 cache，保留local raw8材料查询及完整资源准入；外层exact2/4/8倍wrapper在全部mode跳过彩色cache，下层及Frame后置pass独立。LightTable及同DPI打印保留各自终端。

[Paint/Select高DPI打印profile](text-font-backend-contract.zh.md#cel-paint与select高dpi打印缓存)按owner DPI准备实际owner-sized32/64 cache，保留严格owner-relative child metadata、local材料查询及eager/deferred Texture准入；exact2/4/8倍外层wrapper跳过彩色cache，不opaque补白或查表。同DPI打印、direct LightTable、下层及Frame保留各自终端。

[矢量打印完整DPI分派](text-font-backend-contract.zh.md#cel-矢量缓存完整dpi分派)在既有cache-context/graph/材料/资源证书内准入有限正owner DPI；同DPI彩色传送独立，全部非同DPI actual32/64 cache完整准备后才沿source1 wrapper skip或native default无写入。General source1、LightTable、display及动态cache历史各守独立边界。

显式[General LAYP打印会话](text-font-backend-contract.zh.md#general-layp打印会话)选择当前mode4 raster及独立BYTE/WORD alpha灰叶，保留actual-format fragment cursor、owned padding和严格物理边界；普通Text彩色、Frame及完整Adjust规划独立。旧overload保持Color，General-only显式QImage无需字体，其他producer拒绝且不fallback。

同一显式[Line/Temp LAYP打印分派](text-font-backend-contract.zh.md#line和temp的layp打印分派)完整准备证书内cache，再省略普通Line/Vert转移；Temp保留彩色normal1 LC。活动child不门控这些family，隐藏/null完整准入、actual32/64累计成本/取消、DPI默认skip、单次Adjust和实际QImage/字体能力分支不变；Paint/Select/Ruler/Shape另用下文活动身份/RTTI门控。

[Paint/Select/Ruler/Shape LAYP打印门控](text-font-backend-contract.zh.md#矢量layp选择与raster转换)准入既有actual32/64 cache证书，安全分支完整准备后省略转移。活动选择无效或mode4矢量child因native RTTI不能生成Raster plane，在cache-null/visibility前拒绝；材料/隐藏完整准入、累计资源及取消保留，General灰度、Temp彩色、Text与Frame终端独立。

[有界NotPrint span](text-font-backend-contract.zh.md#notprint保留原始source索引)按完整owner family选择输出，保留原索引及完整Adjust绑定；排除证书内vector仍准备cache，排除Text不生成字体，排除Frame不创建plan。完整列表membership明确属于原版首项循环的现代安全修复，CPU/实际QImage共享成本、取消和保留owner的Color/LAYP终端。

[Stored LightTable cache DPI分派](light-table-render-contract.zh.md#stored参考缓存dpi分派)在既有producer证书内按Ruler/Shape32/64实际owner WH/depth/DPI完整准备，再省略全部非同DPI RGBA转移；完整资源/取消、global copy、Shape/Ruler root count区别、全source straight及后置row独立，None/model及direct-vector重绘证书仍独立。

[Line/Vert/Temp mixed-DPI LightTable重绘](light-table-render-contract.zh.md#line和temp参考源dpi重绘)沿target-sized32几何、逐步owner/target比例、native NULL或affine转换及缩放raw XY；saved LC材料/profile、完整隐藏准入、共享资源/取消和scalar/Adjust/root/row顺序保留，generic/display/print准入独立，Paint/Select沿下文独立材料证书。

[Paint/Select mixed-DPI LightTable重绘](light-table-render-contract.zh.md#paint与select参考源dpi重绘)与Line/Temp共享target32几何比例，global材料query即使zeroXY也保留原版逐步倒数；非零XY Texture沿固定1/16 context inverse再材料inverse。完整隐藏/deferred/query/resource准入、取消及scalar/Adjust/root/row顺序保留，None/model、generic/display/print和stored Shape consumer仍独立。

QSettings 后备存储保留原生 Length 字节以及已编辑偏移和中心的参考 DPI。读取仍兼容旧的标量像素值，并保留其不随 DPI 缩放的像素解释。运行时显示基准在恢复时重建，不作为持久化身份。
