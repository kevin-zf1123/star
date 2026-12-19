# 灯箱 CPU 渲染合同

英文权威合同见 [Light Table CPU Rendering Contract](../light-table-render-contract.md)。

## 范围与所有权

`LightTableScene` 准备不可变参考源，在文档内容与背景之间渲染 CPU 灯箱集合。Canvas 及其 ColorCheck 前取色消费该核心路径。参考源准备和渲染保留文档像素、保存内容、dirty 与历史。

所选原版为 PaintMan 6.6.0.0，x86 PE 基址 `0x400000`，配套 rcwCmn 6.5.8.0。静态依据为PaintMan 和 rcwCmn。`651080 -> 613160 -> 610910` 把各行写入集合缓存，`610100` 再放到主缓存后面。`613250` 固定创建 32 位集合缓存；已检查的主缓存构造器 `650F40` 只选择 32 或 16 位。内部 64 位内核通过显式 core API 提供，未发现 Canvas 的原版 64 位目标生产者。

## 接口与源寿命

```cpp
enum class LightTableSourceMode { All, OnlyLine, OnlyPaint };
Raster prepare_light_table_source(const DocumentData&,
    LightTableSourceMode = LightTableSourceMode::All);
enum class LightTableTextFonts { None, Platform };
Raster prepare_light_table_source(const DocumentData&, LightTableSourceMode,
    LightTableTextFonts, std::stop_token = {});
LightTableScene scene(rows, previous_scene);
PreviewImage set = scene.render(region);
std::vector<PreviewImage> tiles = scene.render_sparse(page_region);
Raster row_target = scene.render_rows(destination, region);
Raster result = light_table_cache_behind(destination, cache, region);
```

`LightTableRow` 包含 ID、可读光栅、六个 double 的仿射矩阵和 `PreviewReferenceOptions`。第零行位于最前。选项记录经过 `rtMulDiv(row_percent,set_percent,100)` 的整数浓度、SeeThrough、Color/Monotone/Halftone 及染色。核心先验证全部行和图块，再保留候选。较宽的位图格式按 `Raster` 读取合同显式归一化为 BGRA32；该安全适配与原版未经检查的 raw offscreen adopt 分开。

准备阶段保留元数据和 COW 图块。复用比较尺寸、深度、分辨率、颜色顺序和完整图块指针表，因此外层 Raster 指针不变时，COW 写入仍使准备失效。每次新场景使用当前变换和行选项。准备须与源写入串行；外部保留的可变 raw tile 字节别名不在快照保证内。

### CEL 源物化

`611D80 -> 440500` 使用源像素尺寸、DPI、透明白 32 位 scratch 和完整可见 owner 栈。family 含 `0x01000000` 的 material owner 浓度重置为 100。主预览的 owner mode2/4 提前终止不截断参考源。深度与 DPI 分派保留 mask 材质、默认无写入叶和 RGB24 物理 lookahead，详见[原生输出合同](../native-image-output-contract.md#45-mask-sources-depths-1-and-8-target-32)。

管理器在应用 ViewLayers 之前验证完整保存源，包括隐藏子平面。Frame `0x40001000` 的子平面（`0x40001008`/`0x40002008`）和 VanishingPoint `0x40020000` 的子平面（`0x40000080`）必须含有已解码的类型化参数，且无 raster 载荷。它们位于 `+0xA8` 的普通图像虚函数为空操作（`nullsub_97`、`nullsub_102`）；辅助线由独立的 `6120E0` overlay 路径绘制。因此，参考源准备只从私有图像载体中移除这些子平面，完整原始文档仍被保留。这两个家族不贡献参考像素。Adjust 不受 ViewLayers 控制，通过变换所分配 owner 的颜色生效，而不绘制自身像素；mask 材质颜色保留独立的终端规则。

All 模式中，恰好一个可见可渲染 owner 且其总保存 plane 数为一时，选择全局 copy profile。可渲染计数排除 family `40000200`、`40001000`、`40004000`、`40008000`、`40010000`、`40020000`。隐藏 plane 仍计数。同 DPI RGBA 普通/白键叶消费 copy 标志；owner mode2 使用 opaque 叶。Mask 与 RGB24 保留各自行为；叶忽略 copy 时，全局标志仍决定是否跳过最终归一化。

OnlyLine/OnlyPaint 选择 family 含 `0x01000000` 的 owner，并按 plane family 的 `0x00010000` / `0x02000000` 重设可见性，覆盖保存的 owner/plane 可见性。OnlyLine 由最后一个匹配 owner 是否恰有一个匹配保存 plane 决定 copy 标志；OnlyPaint 则在任一匹配 owner 恰有一个匹配 plane 时开启全局 copy。实际渲染访问所有匹配 owner。管理器仅在源包含 material owner 时开启类别过滤；否则请求模式保留 All 源，包括普通导入位图。

Copy profile 直接保留渲染器输出通道；否则 `light_table_straight()` 把部分 alpha scratch 转回 straight RGB。Alpha 0/255 保留 RGB，其余通道依次执行：

```text
r = binary64(1.0 / A)
m = binary64(((255 - C) * 255) * r)
Cout = trunc(max(0, binary64(255 - m)))
```

例如 scratch 通道 185、alpha75 得到 16；直接除法得到 17，会改变源缓存。既有 owner renderer 保留自身 family/格式界限；该 preparer 提供参考源上下文。

### 普通Text参考源

显式LightTableTextFonts::Platform overload支持普通Text/Indication的owner density0..100及有限正child DPI，包括mixed child/document DPI。旧双参数符号保留None行为，不隐式生成字体或放宽static cache准入。平台字体请求从raw payload私有重建glyph/leader mask，忽略且保留外部显示cache。字体使用document DPI及正image placement，按owner加anchor绝对投影，沿用[Text image合同](text-font-backend-contract.zh.md)的checked binary64/平台字体适配器，不使用普通view零placement。

Family/Only过滤和保存的可见性先于Text decode及字体初始化；隐藏owner/child、runtime空字符串不初始化字体。没有material owner时，两种Only请求回All并仍渲染Text。可见非空child即使density0或离页仍验证字体。Child浓度/mode/固定色、owner mode及Adjust RGB不影响Text terminal；owner/child逆序，glyph→leader，owner2/4不停栈。

根copy/归一化与Text leaf独立。Owner50、RGB17/34/51、单saved child得到`(137,145,154,127)`；增加隐藏saved child得到`(18,34,52,127)`。后置SeeThrough row50分别得到set-cache `(226,228,231,63)`和`(197,201,205,63)`，不能把row/set浓度并入owner。原版request无BG pointer，也无background-scan/force-white flags，不应用显式或从document推断的背景；不复用Motion的强制no-copy/BG finish。

平台字体路径累计原始及过滤后的元数据、保留的源数据、临时表面、输出、字体、遮罩和渲染的存储与工作量。绘制前检查补齐后的遮罩像素数和文字坐标。General raster和Adjust保留原source profile；准入vector helper混合组合共享准备计费，超出各owner证书的profile明确拒绝；旧None消费者不变。失败/取消不发布source或scene；输出独立于后续raw Text/cache修改，row继续沿COW快照规则。

既有reference model默认调用保留None路线及原helper/cache行为。Model自动选择和UI流程独立于本显式core profile；没有既有LightTable CLI，完整非UI路线为公开source overload进入LightTableScene的row和cache合成。

静态依据为PaintMan ASM876239–876337的611D80 view过滤/material专属浓度覆盖/scale1请求、104542–104551/956708–956719正placement、105045–105068/105570–105575 copy/count与归一化、874183–874193/874333–874342后置row/set浓度。平台字形及x87临界行为不属于原版runtime golden。公开Preview option布局变化要求consumer重编，CEL/DGA/PFF schema不变。

本扩展在macOS arm64通过九项focused：Text LightTable221554、关闭能力source3、既有LightTable67、Text View DPI8778、Text Image DPI49319、Text Density9314、Text MotionCheck9049、CEL Text print5097及Preview6425 checks。新增专项覆盖两family、三种child DPI、浓度0/1/50/100、saved-child计数/straight字面量、可见child交叠、全部color/SeeThrough模式的真实row/cache合成、owner2/4、忽略Adjust/modifier、无BG、过滤/空Text按需初始化、owner相位/负坐标、外部cache/COW快照、取消及共享限制。合法Shape fixture覆盖旧consumer及准入Qt Text混合域。关闭能力实现直接不带私有Qt capability编译，未另跑完整关闭配置。未执行原版、UI/model、Windows、真笔/鼠标或设备验证；命令见英文合同。

### Ruler参考缓存

显式 `Platform`  profile另准入exact Ruler `0x40004000`、owner32/64、有界有限正owner DPI、effective density0..100及modes1..5，沿用[stored Ruler证书](../vector-owner-rendering-contract.md#32-ruler-draw-order)：combined `0x40000001`及四种仅所有权Pure/Vert Line companion、完整隐藏graph、saved profile与LC/MC gate、每块Common材质复位和正序LC/circle继承。有界normal2 cache按owner尺寸/origin0生成，raw owner XY在source终端单次应用；typed位置及child raster-only字段不选择cache。隐藏owner和Only过滤后的Ruler在decode前跳过；child完整准入后才过滤visibility，null runtime cache也在完整准入后跳过。Ruler-only和空Text混合无需字体初始化。

Ruler不计入root renderable-owner数，但同DPI的normal cache→32终端消费全局copy标志。因此一个Text owner加一个saved child，即使另有Ruler仍可copy；copy连A0也写入RGB及缩放alpha。私有cache保留每逻辑块和edge padding的fresh白A0，cache resolve后单次Adjust，再走下文owner-mode transfer，不预先straight；整篇source仍仅在root-copy=false时末尾straight，再独立row/set浓度及色彩映射，无BG finish或main-preview mode栈停止。

空Ruler在单child Text后执行时会以白A0 copy擦掉先画glyph；交换owner则保留Text，增加隐藏saved Text child后copy关闭，保留straight Text字面量(18,34,52,127)，单child raw仍为(137,145,154,127)。安全inverse Adjust下复制空白白A0变成黑A0，missing tile无法覆盖。Red128 Ruler source为(255,0,0,128)，后置SeeThrough row50得set-cache(255,191,191,64)，source与row保持独立。

静态依据为PaintMan ASM876334–876337的611D80→440500，104801–104824/898759–898787的61F5D0在root计数前排除Ruler，105231–105250/105484–105502的普通Ruler+A8，2918339/924721–924741的62E720/null cache/RasterPlane终端，948213–948237/976306–976377的packet root-copy进入64C630并包含A0复制，以及924931–924941/924757–924768/910574–910655/942192–942306的cache producer和Ruler材质/flush。共享fresh白A0证明见[打印合同](text-font-backend-contract.zh.md#纯text-cel打印图像)。重建采用关闭minimum-width/style的有界normal2，原版AA选择与后续partial-refresh历史仍独立。

Raw/filtered元数据、前序owner、Ruler wire/投影、cache backing/scratch及final source共同核算存储和工作量；decode前检查wire扩张/重复校验，cost借用几何并接受累计seed及stop，完整隐藏准入后过滤。实际render前预留保守第二准备work与block metadata，每missing block初始化在分配前收费。Scene渲染和Adjust规划保留source stop；源bytes、外部cache extent、row COW快照和history不改。[有界mixed-DPI cache分派](#stored参考缓存dpi分派)覆盖非同DPI，下文范围外scalar设置仍在域外；旧None/model/UI默认不变。Native schema不改，C++ options consumer须按下文quality接口重编。

macOS arm64八项focused通过：Ruler LightTable12471、Text LightTable221554、关闭能力source3、LightTable Render67、Preview6425、Vector Ruler Render982、CEL Ruler Print2226及Adjust Render509 checks。新增覆盖copy/A0区分、独立source/row字面量、Common/LC材质、alias/profile、child字段、raw/负位置、cache裁剪、隐藏/null/Only、Adjust、空白/edge块、CEL/DGA重开、实际row/cache、COW快照、共享累计限制、分配失败和取消。命令见英文合同；未执行原版、UI/model、Windows、实体输入或设备。

### Shape参考缓存

显式 `Platform`  profile准入exact Shape `0x40002000`，限owner32/64、有界有限正owner DPI、effective density0..100及modes1..5。[Stored Shape证书](../vector-owner-rendering-contract.md#33-shape-draw-order)覆盖combined `0x40000002`、四个仅所有权Pure/Vert Line与两个Face companion、saved profile/gate及solid、gradation、内嵌Texture材料。Normal2逆序child、正序command，每项先Line再首Region Face，分别flush后一次owner resolve。Child完整隐藏graph准入后仅visibility参与，其余Common字段不选择cache。Owner尺寸/origin0 cache仅在外层应用一次raw owner XY；隐藏/Only过滤owner在decode前跳过，Shape-only或空Text混合不初始化字体。

Shape计入root renderable-owner数，空command或null runtime cache亦然。单child Text加空Shape时，两种owner顺序均从source `(137,145,154,127)`变为straight `(18,34,52,127)`；隐藏Shape恢复单Text copy。单Shape加一个合法空combined child可copy，零saved child不可。同DPI typed→32终端消费全局copy，包括A0 RGB覆盖；null cache在完整准入后才跳过。每逻辑块及padding保留fresh白A0；Adjust对resolved cache单次查表，再由整篇source决定straight，无BG finish。Red128 Line加blue128 Face的单child copy保留cache `(170,0,83,191)`，后置SeeThrough row50得到`(224,160,191,95)`。

静态依据为PaintMan ASM898759–898787/104788–104824的61F5D0计入Shape，105045–105068/891640–891644/869344–869348的独立于内容的单saved child判断，2918401/924721–924741/2919448的62E720→63E860→63C4A0及null-cache gate，948213–948237/976306–976377的64C630 copy含A0，以及105569–105598的source归一化。完整load620ED0→62E820→62E800→626610与normal2 command顺序见901819–901850/924893–924941/2918416–2918417/910818–910899/942440–942496/697658–697678。原版cache AA由设置选择；有界normal2、关闭minimum-width/style及fresh白A0沿用print证书，后续partial-refresh历史和原版x87/runtime像素仍独立。

Shape/Ruler共用私有参考cache准备、前序累计storage/work、完整隐藏准入、保守第二准备work、dense block metadata及先收费的空块初始化。Deferred Texture recipe在完整Line/Face/query/material准入前保留encoded状态；snapshot/解压及render准备保留取消。准备源图像时核算累计存储和工作量，archive bytes、外部cache状态及row COW快照不改。其他owner depth及下文范围外scalar设置仍独立，非同DPI沿下文cache分派；旧None/model/UI默认及CEL/DGA/PFF schema不变，C++ consumer须按下文quality选项重编。

MacOS arm64九项focused通过：Shape LightTable6297、Ruler LightTable12471、Text LightTable221554、关闭能力source3、LightTable Render67、Preview6425、Vector Shape Render10241、CEL Shape Print1189及Adjust Render509 checks。新增覆盖root count/空/null、独立cache/source/row字面量、command/child/首Face顺序、companion所有权、saved profile、真实raw/compressed1/32/64-bit Texture、忽略child字段、负位置/裁剪、Only、Adjust/A0 edge、CEL/DGA重开、真实row/cache、COW快照、累计限制、解压前预算拒绝、分配失败及早晚取消。命令见英文合同；未执行原版、UI/model、Windows、实体输入或设备。

### Temp参考源重绘

显式 `Platform`  profile通过target-sized normal1重绘准入Temp `0x20000200`，限owner32-or64/通过[direct mixed-DPI context证书](#line和temp参考源dpi重绘)的有限正owner DPI/effective-density0..100/modes1..5。完整[stored Line graph](../vector-owner-rendering-contract.md#34-line-owners)含四个Pure/Vert alias和隐藏兄弟，完整准入后过滤child visibility。Child与LC逆序，saved LC Color64供材质，无Common-mask归一化。Normal1 A0 LC保留先前ink，区别于独立Motion AA2覆盖；child其他Common字段不选择渲染。隐藏/Only过滤owner在decode前跳过，Temp-only或空Text source不初始化字体。

Source使用document尺寸/DPI，raw owner XY在render context内移动几何，terminal接收XY0。较小的saved owner尺寸不裁掉document内几何；与print的owner-sized cache不同，裁剪发生于重绘而非cache resolve之后。原版62F4A0直接解引用cache carrier，重建在完整graph/resource准入后拒绝缺失runtime carrier，不借用print null-cache no-op。原版carrier/offscreen临时交换以私有raster表达，不修改archive bytes、runtime状态或外部cache extent。

可见Temp即使无command仍计root count。Sole owner加单saved child才copy；零child或多一个隐藏saved child均关闭copy。空Temp亦使单Text source从raw `(137,145,154,127)`变为straight `(18,34,52,127)`，隐藏Temp恢复raw copy。Fresh target每逻辑块及padding保留白A0；单次Adjust后normal typed终端消费global copy，包括mapped latent A0 RGB。整篇straight与后置row/set浓度仍独立。测试顺序下重叠red128/blue128 LC得到copied source `(83,0,170,191)`，SeeThrough row50后得`(191,160,224,95)`。

静态依据为PaintMan ASM876263–876277/876334–876337的611D80质量flag，105231–105250的440500 bit200→62F4A0及强制temporary，926091–926134/926137–926198/926200–926305的carrier解引用、target尺寸、XY matrix、重绘和temporary transfer，926840–926915/962828–962880的62FC10→6453C0逆child/normal1逆LC，以及675665–675676/968032–968127的LC材质/A0。Carrier终端链为63E860→63C4A0→64C630，同DPI packet/copy传递见950939–950975/948213–948237/976306–976377；沿用visible owner/saved-child计数。RcwCmn ASM144261–144262/144321–144340/166570–166585的SDK32初始化和完整block clear支持fresh白A0。原版quality0为normal1，非零quality为AA2；既有overload选择Normal1，下文显式quality重载另准入AA2；app质量偏好接线及原版runtime像素仍独立；mixed DPI沿下文direct重绘证书。Print full-load normal1 cache及Motion AA2 helper仍为独立consumer。

Wire/投影、完整隐藏图、source metadata、scratch/result、dense target backing与前序owner共同核算存储和工作量。Stored_line_reference_costs已含重复准备work，wrapper不再次double；block metadata与missing block初始化在分配前收费，准备/Adjust/render均保留stop。Temp的effective density0..100及数值mode1..5使用下文共享终端；旧None/model/UI默认及CEL/DGA/PFF schema不变，C++ consumer须按下文quality选项重编。

MacOS arm64十一项focused通过：Temp LightTable12435、Shape LightTable6297、Ruler LightTable12471、Text LightTable221554、关闭能力source3、LightTable Render67、Preview6425、Stored Line367、Stored Line Output20、CEL Temp Print2220及Adjust Render509 checks。新增覆盖normal1/AA2 A0差异、小owner target重绘及负edge裁剪、saved profile/四种grammar、顺序/材质/元数据、root count/空/零child、安全carrier拒绝、fresh mapped A0/edge、真实Text/row/cache合成、CEL/DGA重开、COW快照、累计storage/work、分配失败及取消。命令见英文合同；未执行原版、UI/model、Windows、实体输入或设备。

### 普通Line参考源重绘

显式 `Platform`  profile准入Line `0x22100000`与Vert-Line `0x24400000`，限owner32-or64/通过[direct mixed-DPI context证书](#line和temp参考源dpi重绘)的有限正owner DPI/effective-density0..100/modes1..5，与Temp共用有界[normal1 target重绘](#temp参考源重绘)。两者均准入完整stored Line graph、四个Pure/Vert child alias、saved endpoint profile及隐藏兄弟。Pigment来自LC Color64，不使用ordinary display cache的child Common RGB/Raster8归一化。LC blue128、Common opaque green时，显式 `Platform`  source为`(0,0,255,128)`，旧None profile仍独立输出green display-cache结果。

Raw owner XY单次进入document-sized geometry context，typed terminal接收XY0；saved owner即使仅1像素，仍保留document内(16,8)的LC。Child/LC逆序、fresh白A0、单次Adjust、root copy、整篇straight及后置row/set浓度遵循Temp重绘合同。可见空owner仍计数；sole owner加单saved child可copy，零child或增加隐藏saved child不可。隐藏/Only过滤owner在decode前跳过；缺runtime carrier在完整隐藏准入后安全拒绝，对应原版无guard的解引用。累计资源、取消、raw bytes、外部runtime状态及row COW沿共享准备合同。

静态依据为PaintMan ASM902137–902152/907341–907349的22100000/24400000→621190→624500同CVectorLineLayer，2918064/2918074/2918089/2918104–2918105的cache/load/count及+E4=62FC10/+E8=62D220，891540–891544/105231–105250的family bit200→62F4A0，926091–926305的target重绘/XY/typed carrier transfer，以及926840–926915/962828–962880/675665–675676的四child alias、normal1逆LC材质。Pure/Vert通过645960/645BC0保留共同Line RTTI，见945779–945794/963509–963550/963838–963865。Root count、typed copy/A0及quality0/AA2选择见Temp小节。既有overload选择Normal1，下文quality重载另准入AA2；其他owner元数据域、app偏好接线、None/model默认、ordinary display及Motion仍独立。Native schema不变，C++ options consumer须按下文quality选项重编。

MacOS arm64十二项focused通过：Line LightTable24840、Temp LightTable12435、Shape LightTable6297、Ruler LightTable12471、Text LightTable221554、关闭能力source3、LightTable Render67、Preview6425、Native Line Cache160、Stored Line Output20、CEL Line Print2222及Adjust Render509 checks。新增覆盖两个owner、实际四alias grammar、Pure/Vert混合兄弟、LC/Common/None颜色区分、document/owner裁剪、raw/负位置、saved profile、真实Text/root计数、空/零/null边界、Adjust/A0/edge、CEL/DGA重开、真实row/cache合成、COW快照、累计预算、分配失败及取消。命令见英文合同；未执行原版、UI/model、Windows、实体输入或设备。

### Paint与Select参考源重绘

显式 `Platform`  profile准入Paint `0x21200000`与Select `0x20800000`，限owner32-or64/通过[Paint mixed-DPI context证书](#paint与select参考源dpi重绘)的有限正owner DPI/effective-density0..100/modes1..5，经document-sized normal1重绘。既有source预处理将Paint material family浓度强制100，Select保留自身density0..100。四Pure/Vert Line与两Face alias准入完整[Paint图及材料证书](../vector-paint-contract.md#lighttable-normal1-reference-source)，包括隐藏兄弟及Border。Child完整准入后visibility决定绘制；Common色彩、浓度/mode、raster尺寸/depth/DPI、raw/typed位置不选择该直接重绘；opaque child与raster carrier仍不准入。

Child逆序，每child内LC逆序、全部saved Face正序。Normal1全覆盖样本直接在同target scratch的已有alpha下方合成，A0不写，无per-child companion flush或AA2 resolve。同child重叠red128→blue128 Faces得到cache `(170,0,83,191)`，AA2 display cache则让blue128覆盖同child scratch。Paint不受Shape首Region Face限制。分成两个saved child后foreground反转且root copy关闭，source为`(84,0,170,191)`。独立solid-only AA1 Face/selection API仍是覆盖语义。

Raw owner XY单次进入几何，carrier terminal接收XY0，owner尺寸不裁掉document内几何。Root saved-child计数、typed copy/A0、单次resolved-cache Adjust、整篇straight及后置row浓度沿其他normal1 source；空Paint/Select加Text具有相同root归一化字面量。单child重叠Face source经SeeThrough row50后为`(224,160,191,95)`。空logical block及padding保留fresh白A0；缺runtime carrier在完整准入后安全拒绝，因为原版62F4A0无null gate。Archive/runtime cache状态及history不改。

Only保留既有family-bit规则：mixed Paint的首Pure alias21110001在OnlyLine得到blue128、OnlyPaint得到red128；第二Pure alias21120001无OnlyLine bit而排除。无material owner时请求退回All，包括Select。Face-only/mixed/空normal1 owner共用deferred材料准备；完整Line/Face/query/storage/work准入先于gradient快照或Texture解压。同DPI下Solid/gradation/embedded Texture沿已有sampler，normal1 raw16步长不同于AA2 raw8；mixed DPI沿下文逐步倒数query。Wire扩张、保留graph/material、scratch/result、dense backing及前序owner共同核算存储和工作量；保守第二准备、block metadata及空块初始化在output前收费。取消不发布半成品。

静态依据为PaintMan ASM2918166–2918167/2918229–2918230的两个+E4=62FC10，105231–105250/926091–926305的direct temporary/target尺寸/XY matrix/typed transfer，926840–926932/962828–962880/966112–966132的逆child/LC及正序全部Face，675580–675592/668607–668627的LC/Region gate区别，668737–668775/668662–668683的材料1/2/4，789413–789417/789541–789547的normal1跳过flush/resolve，以及971107–971138/968032–968127的全样本合成/A0。同DPI下967917–967948/794617–794693/789946–789956的material query保留raw16 normal1与raw8 AA2步长。Paint仍沿既有derived router gate投影证书，不新增所有stale native cache一致性声明。非零quality AA2通过下文显式选项准入，其他owner元数据域及原版runtime像素仍独立；旧None/model/Motion及ordinary AA2 display/print路线不改，C++ consumer须按下文quality选项重编。

MacOS arm64十三项focused通过：Paint LightTable9473、Line LightTable24840、Temp LightTable12435、Shape LightTable6297、Ruler LightTable12471、Text LightTable221554、关闭能力source3、LightTable Render67、Preview6425、Vector Paint Document4320、Vector Face Render117403、CEL Paint Print1222及Batch Driver77 checks。新增覆盖全Face normal1/AA2区别、顺序/A0/material、两owner/六child grammar、忽略Common字段、target几何/位置、浓度和Only位、真实Text/root count、Adjust/A0 edge、真实row/cache/COW、CEL/DGA重开、Face-only/mixed共享seed、解压前拒绝、安全carrier拒绝、分配失败及取消。命令见英文合同；未执行原版、UI/model、Windows、实体输入或设备。

### 显式直接矢量质量

五参数`prepare_light_table_source(data, mode, LightTableTextFonts::Platform, LightTableVectorQuality::AA2, {})`在owner32-or64/effective-density0..100/modes1..5及各consumer DPI证书内（五个direct family均沿下文各自几何/材料证书准入有界mixed DPI），为直接Line/Vert-Line/Temp/Paint/Select source选择Normal1或AA2。AA2要求显式 `Platform`  profile，但非Text图仍不初始化字体。旧二参数和font/stop符号保留原行为，后者委托Normal1。新重载必须传stop，以免旧第四参数`{}` stop-token调用产生歧义。非法enum、None+AA2，或`Platform` reference/非Motion/非plane之外的Preview quality flag均拒绝。

原版611D80读取app quality，非零时置440500 flag0x200（PaintMan ASM876263–876277/876334–876337）。Bit200 family经62F4A0传入5E0340：零为normal1、非零AA2，reverse固定1，无fractional4请求（105231–105250/926232–926259/794549–794595）。AA2保留target尺寸和raw owner XY，但LC正序，全样本含A0覆盖同child scratch；逐child flush到companion，末尾一次resolve，Face仍正序。Normal1原顺序和直接under-alpha合成仍可独立选择。

同child red128→blue128 LC在Normal1为copied cache `(83,0,170,191)`，AA2为blue128；末LC为blue A0时，Normal1保留red128，AA2清同child样本。同child两Face在Normal1为`(170,0,83,191)`，AA2为blue128；末Face A0同样区分保留/覆盖。不同child仍按companion合成。Ruler/Shape沿独立stored cache producer，两quality逐像素相同；General/ordinary Text终端、root计数、整篇straight、后置row/set浓度及无BG政策不变。

AA2 Line/Temp的cost与render选择同sampling context。Reference Paint/Select在两quality均强制joint/deferred，含Face-only/空图；ordinary AA2 Document/Motion/print保留既有路线和metadata准入。完整隐藏/source/query/material预算先于Texture解压，重复准备及dense白A0与前序成本共享，stop保留至render。Quality准备不改native bytes/runtime cache/row COW。该选项仅显式core接口，app偏好/UI接线、其他owner profile和原版runtime golden仍独立。

公开PreviewOptions末尾增加`reference_vector_aa2`，C++布局/按值ABI改变，consumer必须重编；旧source overload符号保留，CEL/DGA/PFF schema不改。

MacOS arm64十三项focused通过：LightTable Quality4701、Paint LightTable9473、Line LightTable24840、Temp LightTable12435、Shape LightTable6297、Ruler LightTable12471、Text LightTable221554、关闭能力source4、LightTable Render67、Preview6425、Vector Paint Document4320、CEL Paint Print1222及Text MotionCheck9049 checks。新增覆盖LC/Face顺序/A0、旧typed/bare stop、非法quality/profile、Ruler/Shape/General/Text不变、target位置/child字段、六grammar、真实raw/compressed1/32/64-bit Texture和gradient、mapped A0/edge、CEL/DGA重开、真实row/cache/COW、共享seed、解压前拒绝、carrier安全及取消。关闭能力producer在两quality均拒绝参与绘制的Text。命令见英文合同；未执行原版、UI/model、Windows、实体输入或设备。

### 矢量参考owner浓度与mode

显式 `Platform`  profile的Ruler、Shape、Line、Vert-Line、Temp、Paint及Select证书准入effective owner density0..100和数值mode1..5。两种直接矢量quality均在cache resolve和单次Adjust后使用同一外层typed32终端。Paint212沿source预处理将material family浓度强制100；Select208使用保存的浓度。几何及child材质alpha独立于这次外层浓度。

| Owner mode | Typed32 transfer | Effective density | Leaf中的root copy |
|---|---|---|---|
| 1、3、4、5 | Normal | 保存的owner百分比 | 消费，含A0 RGB |
| 2 | Opaque present-sample | 100 | 局部忽略 |

Fresh carrier的child mode为1，因此owner5即使对白RGB/A128也走normal，不触发child-mode5白键。数值mode3按normal分支处理，不推定其UI含义。Reference遍历继续经过owner2/4；mode2局部忽略copy不改变整篇root-copy归一化决定。例如不计数的小Ruler2保留自身owner-sized cache之外的单child Text raw像素；opaque直接重绘覆盖document-sized temporary，Ruler/Shape仍受owner cache范围限制。

BYTE cache的normal终端计算`D8 = rtMulDiv(255, owner_percent, 100)`、`Aout = (As * (D8 + 1)) >> 8`。已有千分位量化舍入在1%、50%、100%分别得到D8=3、127、255；A128对应A2、A64、A128。Copy保留A0 RGB；noncopy的A0不出墨，但density0仍完整准入/渲染、响应取消并保留owner计数。蓝/A64 source再经SeeThrough row50得到set-cache `(223,223,255,32)`；owner2强制蓝/A255 source，其row50为`(128,128,255,127)`。

Mode2将fresh白/A0按present-sample opaque算术转移，也消费Adjust后的颜色。Null策略仍按consumer区分：Ruler/Shape完整准入后跳过空cache，直接重绘安全拒绝缺carrier。浓度/mode准入不改累计账本、deferred材料、source/cache快照或native bytes。Mixed DPI及证书外scalar仍独立；None/model默认、ordinary display、print及Motion保持各自profile。本scalar扩展不新增公开布局或文件schema变化；上文quality选项的重编要求仍适用。

静态依据为PaintMan ASM947807–947809的63C4A0 carrier-parent owner，947904–947938的owner2强制selector1/density100、仅child5白键及target32浓度，868511–868514/925011–925024的fresh child mode1，104545–104557/950939–950942的zero force-density packet传递，975571–975578/975812–975817的64C630 opaque先于copy读取，以及976306–976377/976420–976548的normal copy/complement。105504–105575保留owner遍历及全局归一化；105238–105250/926094–926117/926225–926259的强制temporary使density0仍完整生产。

`paintman_vector_reference_opacity_contracts`通过693项CPU检查，覆盖七owner、两quality、五mode及density0/1/50/100，另验白owner5、局部opaque/全局copy、低层遍历、mapped空白、owner/document范围、source/row独立浓度、latent A0、隐藏坏图、scalar拒绝、late取消和null策略。MacOS arm64十二项focused source/quality/Text/Adjust/Preview suite通过，命令见英文合同；未执行原版、UI/model、Windows、printer或实体输入。

### Depth64直接参考owner

显式 `Platform` 直接重绘按各consumer DPI证书及上文scalar范围准入Line22100000、Vert-Line24400000、Temp20000200、Paint21200000和Select20800000的saved owner depth32/64；Line/Vert/Temp沿[Line mixed-DPI证书](#line和temp参考源dpi重绘)，Paint/Select沿[材料相关mixed-DPI证书](#paint与select参考源dpi重绘)。Normal1与AA2均重绘到document-sized actual target32。LC/Face solid Color64取各WORD高BYTE，gradient及内嵌Texture沿target32材料采样。Child raster depth和旧carrier backing depth不选择temporary格式。

原版440500默认depth32，仅flags bit8才扫描raster child以提高depth；611D80只传quality/filter相关flags，不置bit8。62F4A0按actual target depth/尺寸/DPI建scratch，绘图后临时替换carrier offscreen/DPI，完成一次typed transfer再恢复。63C4A0读取actual source/target offscreen depth，而非saved Common depth，所以owner64仍走source32→target32，不读取或缩减旧WORD cache像素。Target几何、raw XY、quality、scalar终端、root copy/straight、Adjust与后置row继续沿owner32规则。

Wire、geometry、材料、scratch及完整隐藏准入共用target32计费。缺carrier安全拒绝；预算和取消保持源bytes及runtime cache extent。真实CEL/DGA的depth64 metadata仍保存。None/model、ordinary display及其他consumer保留各自证书；Ruler/Shape既有cache transfer沿下文独立WORD政策；Target64输出在本直接profile之外，各family沿下文有界mixed-DPI节。本扩展不新增公开ABI或native格式变化。

静态依据为PaintMan ASM104213–104273/876263–876337的request output32及flags，926032–926383完整62F4A0（926114–926133 target scratch、926268–926305 carrier swap/restore），794405–794415的5E0340 actual格式，950939–950975/868638–868761的临时carrier DPI分类，947900–947909/948138–948237的actual depth/typed32，926829–926938的child dispatcher，675593–675676/668644–668775的target-depth材料，以及104788–104824/898759–898787/105045–105068不读depth的root count。

`paintman_vector_reference_depth_contracts`通过753项CPU检查，使用五family/两quality的serialized64 fixture。独立高BYTE字面量覆盖四LC与两Face alias、raw/compressed1/32/64 Texture、gradient、全部数值mode及density0/1/50/100。整篇owner32/64 source parity覆盖mixed LC/Face、target/raw位置、真实Text/Adjust、latent A0、row/cache/COW及DGA重开；另验隐藏坏图、缺carrier、累计storage/work、解压前拒绝、late取消、独立Ruler/Shape cache-depth证书及不变的None边界。MacOS arm64十三项focused source/quality/Text/Adjust/Preview通过，命令见英文合同；未执行原版、UI/model、Windows、printer或实体输入。

### Depth64既有参考缓存

显式 `Platform`  Ruler/Shape profile为saved owner32/64及effective density0..100/modes1..5定义同DPI typed终端；私有normal2 cache使用owner实际深度、尺寸和DPI；owner64保留WORD材料、companion flush及resolve，包括mixed部分合成的低BYTE收窄。直接矢量quality选项不改变该stored-cache采样政策。Raw owner XY在resolve后单次应用，最终LightTable source仍32。

62EA60的fresh raster carrier继承owner depth，63C1A0→63ED70按owner尺寸建actual32/64 backing；620ED0→62E820完整载入重建，ordinary62E720经63E860→63C4A0转移。Source64/target32选择64DE10，使用`D8=rtMulDiv(255,owner_percent,100)`、`A8=(As16*(257*D8+1))>>24`，乘积使用宽整数。Resolved A32768在density0/1/50/100得到A0/A1/A63/A128，独立BYTE cache A128则为A0/A2/A64/A128。RGB在WORD resolve及单次Adjust后才缩窄；normal copy保留A0 RGB，owner2局部opaque100忽略copy，整篇root计数/straight仍独立。Fresh child mode1使owner5仍normal；Ruler不计root count、Shape计入，两者null cache在完整隐藏准入后跳过。

SDK64完整256×256物理块及padding初始化为RGB48白/A16零，私有cache保留每逻辑块backing；inverse BYTE表下空白copy可得black/A0，opaque present为black/A255。Source metadata、完整隐藏graph/material、八字节tile、重复准备、block metadata及空白初始化计入此前的存储和工作总量；拒绝和取消不发布source/runtime状态。None/model及其他cache consumer保持自身证书；非同DPI沿下文[stored cache分派](#stored参考缓存dpi分派)，动态cache刷新及原版runtime像素独立，无公开ABI或native schema变化。

静态依据为PaintMan ASM925005–925024/925347–925371的carrier构造，946133–946148/947447–947460/951605–951639的继承depth/WORD backing，901819–901850/924815–924941/794405–794415的完整load actual context，910574–910655/910818–910899/942207–942243/675593–675631/668644–668709的Ruler/Shape/WORD材质，789418–789454/789585–789641/968226–968277的WORD flush/resolve及mixed收窄，948242–948269的source64→32，以及977933–977976/978179–978219/978580–978655/978715–978778的64DE10浓度/opaque/copy/normal；rcwCmn ASM144374–144391/144541–144561/149279–149338独立证明WORD白A0初始化及完整block clear。

`paintman_vector_reference_cache_depth_contracts`通过294项CPU检查，覆盖serialized Ruler/Shape64、WORD/BYTE浓度区别、gradient先得WORD31743/33791再缩为BYTE123/131、两quality/全部scalar、copy/opaque/Adjust/Text root、source/row alpha63→31、owner范围/raw XY、DGA重开、真实raw/compressed1/32/64 Texture、saved profile、隐藏空edge block、null/坏图、八字节累计存储、分配前拒绝及524288-byte cache tile取消。MacOS arm64十六项focused source/quality/Text/Adjust/Preview及Ruler/Shape primitive通过；命令见英文合同。未执行原版、UI/model、Windows、printer或实体输入。

### 平移Paint与Select的材料查询

Document DPI下，显式 `Platform`  Paint/Select参考源在raw owner XY非零时启用原版affine context，覆盖owner32/64、两quality及Face-only/mixed Line/Face；XY0保留无matrix路线。Ruler/Shape仍在owner-local stored cache内采样材料，再独立外层XY；Line/Vert/Temp solid LC沿等价整数几何定位。

Context保留`origin=(-X,-Y)`供准入及work估算，实际使用`M={.0625,0,X,0,.0625,Y}`及`Minv={16,0,-16X,0,16,-16Y}`。几何为`floor(M*raw_point*sample_factor)`，对应Transfer(XY*16)后Scale(1/16)。Gradation则查询global target raw sample：`q=floor(global_sample*16/sample_factor)`，不减owner XY，也不平移saved轴。Opaque red→blue raw128..384、ownerX4、target(20,12)的Normal1为`(63,0,191,255)`，AA2以rawX320/328得到`(59,0,195,255)`；XY0 target(16,12)仍分别`(127,0,127,255)`及`(123,0,131,255)`。

Texture按原版次序复合`N*T`，同DPI的`N=Translate(-X,-Y)`，T为已有逆材料矩阵；乘矩阵后DWORD截断，再repeat/clamp。一般scale/rotation下，这不同于T直接查询owner-local raw坐标。认证2×2 repeat Texture的origin128/scale128、ownerX4、target(20,12)为red；XY0 target(16,12)为green。Scale16是两种表达式等价的控制。实现复用已有affine query/Texture machinery，共享pixel writer及saved材料参数不改。

Affine几何、block routing、材料query认证和deferred Texture共同核算存储和工作量，并检查取消请求，raw origin仍供保守准入。Target resolve后单次Adjust，再保留owner scalar/root copy/straight及后置row浓度顺序。Native bytes/runtime cache/history不改；Mixed DPI沿下文材料相关context，None/model、stored-cache consumer与原版runtime像素仍有独立证据，无公开layout/ABI或native schema变化。

静态依据为PaintMan ASM926145–926198的非零XY matrix/零XY bypass，666706–666765的Double变换/AA/floor，794567–794693/967921–967942的target block/global query，668753–668760/671752–671837/926879–926915/966120–966126的无owner平移gradient准备，672025–672066的WORD插值，702231–702243/789239–789251/2911537的context inverse缩放，702286–702364的Texture cursor/repeat，以及rcwCmn ASM74779–74796/75501–75539/76718–76748/76962–76969的matrix scale/截断/乘法次序。

`paintman_paint_reference_material_phase_contracts`通过536项CPU检查。覆盖两owner/两depth/两quality/两Face alias、Face-only/mixed、正负X及非零Y几何、独立gradient/Texture字面量、XY0/scale16控制、raw/compressed1/32/64 Texture、单次Adjust、真实row50、DGA重开、stored Shape控制、累计资源、隐藏坏图及late取消。MacOS arm64十七项focused source/quality/Preview/Adjust、Paint Document和Clipboard通过，命令见英文合同；未执行原版、UI/model、Windows、printer或实体输入。

[CEL Ruler/Shape WORD打印profile](text-font-backend-contract.zh.md#cel-ruler与shape的word打印缓存)另消费同actual-depth cache证书；zero packet关闭copy/root归一化，complement alpha保留至Frame后raw白纸结束。上文LightTable source及后置row政策保持独立。

[Paint/Select WORD打印profile](text-font-backend-contract.zh.md#cel-paint与select的word打印缓存)另消费owner-sized actual32/64 normal2 cache，保留Paint212/Select208保存浓度、WORD每child flush及Texture解压前八字节预留，再转target32纸面；直接LightTable source仍为target32并保留自身owner预处理。

[Temp WORD打印cache](text-font-backend-contract.zh.md#cel-temp的word-normal1打印缓存)另消费owner-sized actual32/64 normal1 LC像素，私有WORD producer保留compose产生的A0 RGB供opaque/Adjust终端；direct LightTable target32及其他output发布政策仍独立，八字节backing共用Plain1x成本计划。

[Line/Vert WORD打印分派](text-font-backend-contract.zh.md#cel-line与vert-line的word缓存分派)有独立actual64 fresh-cache证书：真实Raster8 mask沿target64 default skip保留白/A0，再进入normal或opaque/Adjust终端；完整准备及八字节计费保留，普通display仍限32，direct LightTable另走target32 LC材料。

[Temp高DPI打印profile](text-font-backend-contract.zh.md#cel-temp高dpi打印缓存)先按actual owner DPI准备32/64 cache，再进入exact2/4/8倍scaled source-depth skip；mode2也保留下层，同DPI输出及direct LightTable重绘保留独立终端，完整准入/成本/取消仍先于skip。

[Line/Vert高DPI打印profile](text-font-backend-contract.zh.md#cel-line与vert-line高dpi打印缓存)使Raster8及正式cache32/64均按actual owner DPI准备，再沿外层exact2/4/8倍彩色cache skip，mode2也透出下层；同DPI终端、display及direct LightTable仍按独立profile，完整资源与取消保持有效。

[Ruler/Shape高DPI打印profile](text-font-backend-contract.zh.md#cel-ruler与shape高dpi打印缓存)按owner DPI完整准备实际owner-sized32/64 cache，保留local raw8材料查询及完整资源准入；外层exact2/4/8倍wrapper在全部mode跳过彩色cache，下层及Frame后置pass独立。LightTable及同DPI打印保留各自终端。

[Paint/Select高DPI打印profile](text-font-backend-contract.zh.md#cel-paint与select高dpi打印缓存)按owner DPI准备实际owner-sized32/64 cache，保留严格owner-relative child metadata、local材料查询及eager/deferred Texture准入；exact2/4/8倍外层wrapper跳过彩色cache，不opaque补白或查表。同DPI打印、direct LightTable、下层及Frame保留各自终端。

[矢量打印完整DPI分派](text-font-backend-contract.zh.md#cel-矢量缓存完整dpi分派)在既有cache-context/graph/材料/资源证书内准入有限正owner DPI；同DPI彩色传送独立，全部非同DPI actual32/64 cache完整准备后才沿source1 wrapper skip或native default无写入。General source1、LightTable、display及动态cache历史各守独立边界。

显式[General LAYP打印会话](text-font-backend-contract.zh.md#general-layp打印会话)选择当前mode4 raster及独立BYTE/WORD alpha灰叶，保留actual-format fragment cursor、owned padding和严格物理边界；普通Text彩色、Frame及完整Adjust规划独立。旧overload保持Color，General-only显式QImage无需字体，其他producer拒绝且不fallback。

## Stored参考缓存DPI分派

```cpp
auto source = retas::prepare_light_table_source(data,
    retas::LightTableSourceMode::All, retas::LightTableTextFonts::Platform,
    retas::LightTableVectorQuality::Normal1, {});
```

显式 `Platform`  profile在既有context、curve-step、geometry、材料及资源证书内，准入Ruler/Shape actual32/64 cache的有限正owner DPI，target DPI仍须有限正。Cache及normal2使用owner WH/depth/DPI、origin0/base16/无affine，不因document DPI改为document-sized。Owner DPI变化可能改变曲线细分，不能声称cache像素恒定；None/model默认、直接Line/Temp/Paint重绘和print仍属独立consumer。

Owner DPI精确等于target document DPI时，沿既有typed终端应用XY、density/mode、Adjust及global copy。精确2/4/8倍的selector−1/−2/−3 wrapper仅接受source1，actual32/64不写；其他准入非同DPI（16/32倍、倒数、非幂及相邻binary64）沿default无写入，不替换为RGBA重采样、opaque空白填充、RGB查表或copy写入。Source component保留已准备Raster，只令transfer rectangle为空，完整source栈不删减。

Reference packet+2C=1且owner+A8的arg8=0，因此global LAYP在这里不进入活动child Raster路径。Root copy是packet+30，+1C仅为carrier visibility override；二者均不能绕过DPI/source-depth gate。Root count先于cache分派且不读DPI/ink/cache presence：Ruler排除，Shape即使null/空/非同DPI仍计数；完整source独立决定straight，之后才处理row/set浓度。

单个空Shape+inverse Adjust在同DPI copy为black/A0，非同DPI则保留white/A0，即使global copy为真或owner2也不补色。真实Text50单独为raw(137,145,154,127)，加非同DPI Ruler保留该root profile，加Shape则全source straight为(18,34,52,127)。独立Color row、seeThrough=false、opacity50分别得到(226,228,230,255)与(196,200,205,255)；A0 sample在全部row mode均早返。

可见owner/隐藏child完整graph及deferred材料准入先于no-write分派。实际32/64 cache、重复准备、完整白/A0物理块及padding、block metadata、source/target输出、前序owner和真实Texture snapshot共同核算存储和工作量；null cache仍先成本准入后按既有政策跳过生成。最后cache/空块分配后在source发布前poll stop。非法owner DPI或原生curve-step/context（包括step<1或>INT_MAX）仍拒绝；源bytes、runtime cache extent、row COW snapshot和history不变，不改public symbol/layout、原生schema或UI默认。

静态依据为PaintMan ASM876272–876277/876332–876338/104213–104218/104291–104304的reference target32，104542–104557/105494–105502的+2C packet/arg8，105045–105068/948213–948237的+30 copy，950927–950936的+1C visibility，924672–924678/924721–924741的LAYP bypass/cache，925015–925024/925359–925363/946122–946148/947447–947460/951605–951644的actual owner cache，901819–901850/924819–924820/924915–924941/794405–794425的actual-DPI context，868638–868761/950943–951025的DPI switch，949531–949547/949181–949198/948802–948820的source1 wrapper，104788–104824/898759–898787的独立count，105569–105575/105735–105775的source finish和910574–910655/910818–910899的不变producer。

`paintman_vector_reference_cache_dpi_contracts`在macOS arm64通过6729项CPU检查，十四项focused source/quality/Preview/Adjust/primitive通过。覆盖双owner/depth/quality、有效DPI selector/ULP、scalar mode/浓度、同DPI有色对照、opaque/inverse A0区别、CEL/DGA、actual ownerDPI准备、隐藏/null坏图、真实cache/末空块/Texture分配取消、八字节/前序资源、严格数值、None隔离、真实Text rootcount和实际row字面量。未执行原版、widget、Windows、printer、数位笔或鼠标；Direct-vector mixed DPI沿下文有界重绘证书，动态cache历史独立；命令见英文合同。

## Line和Temp参考源DPI重绘

显式 `Platform`  LightTable source准入Line221、Vert-Line244及Temp20000200 owner32/64，owner和target DPI须有限正且通过完整native context/graph/profile/resource证书。Normal1与AA2重绘fresh document-sized target32，mixed DPI会产生缩放后的彩色几何；不重用或重采样旧Common-color/Raster8或actual64 cache。Paint/Select mixed-DPI重绘沿下文独立材料证书；None/model默认、ordinary display、generic stored output与Temp print仍有独立准入。

Do为owner Common DPI，Dt为实际document target DPI。每个b64沿既有PC53证书独立舍入binary64：

```text
S = b64(b64(Do / Dt) * 16)
k = b64(1 / S)
tx = b64((rawOwnerX * 16) * k)
ty = b64((rawOwnerY * 16) * k)
M = { k, 0, tx, 0, k, ty }
det = b64(k * k)
invdet = b64(1 / det)
inverseDiagonal = b64(k * invdet)
inverseTranslationX = b64(b64(-tx * k) * invdet)
inverseTranslationY = b64(b64(-ty * k) * invdet)
```

Raw owner两轴均零时保留native NULL converter：几何用floor(raw×(sampleFactor/S))，origin0，raw block按S构造。否则由Transfer(rawXY×16)后Scale(k,k)产生M与逐步inverse，owner XY也乘Dt/Do；几何先M再sampleFactor及floor，逆block边界向零截断后进入saved LC/model coarse gate。重建拒绝signed32 rawXY×16溢出、非有限或不可表示的matrix/inverse/raw-block/fixed-point值；把表达式合并为(raw+16×XY)/S或直接填理想inverse会改变像素和gate。

当 S 为 32、图层位置为 (−16, −8) 时，水平线测试样本的原始 Y 坐标为 112 到 144。页面上沿在原始坐标 128 处，剩下的半像素在 Normal1 下两个边界都落到第 0 行，在 AA2 下分别落到第 0 和第 1 行。PaintMan 6.6.0.0 的 `5DEB60` 建立边表时跳过等高点对。边数为零时直接跳到 `5DF028`，不执行水平边补画，见宿主清单第 791954–792019 行。因此左上角像素在 Normal1 下透明，在 AA2 下有覆盖。原点移动到 Y 为 −7 时，保留完整一行，两种采样下都有覆盖。[位置测试](../../tests/line_reference_dpi_contracts.cpp)检查了这两个位置。

S24、ownerXY(4,−2)时，raw上边224映射7.999999999999999，Normal1 floor7、AA2 floor15。Opaque水平body下边raw288，在中心列y6…11的alpha为Normal1 `[0,255,255,255,255,0]`、AA2 `[0,127,255,255,255,0]`，横边cleanup包含下边。S56的inverse diagonal为0x1.c000000000001p+5；ownerX−5使inverse block-left为79.99999999999999、截断79，saved LC right80通过、right79跳过。OwnerX+5使left截断为−79，right−79跳过、right−78通过。Saved gate只做coarse准入，不把真实几何裁成该矩形。

LC材料取actual target32的高BYTE；saved owner32/64及child Common DPI/color/WH/XY/density不替换它。四Pure/Vert alias、saved endpoint、fixed/variable和open/closed沿既有ownership/数值证书。Body curve step保留逐步targetDPI×S，圆cap和kind2端点细分使用S；两quality均关闭converter fine-step。Normal1逆LC，AA2正LC、每child flush后一次resolve。只有新增私有reference context允许非affine有限正S不等于16；target32、1x/2x、无fine和nonaffine origin0仍必需，三个bit profile仍显式按1bit计费。

完整隐藏child decode、ownership/数值校验、重复准备、actual target32 backing/metadata、最终fresh白A0块和前序owner共同核算存储和工作量。缺native carrier仍在完整准入后安全拒绝；最终blank allocation之后poll stop才发布source。Owner WH不裁target几何，CEL/DGA字节、runtime extent与snapshot不变。派生curve step须1…INT_MAX，有限正DPI本身不保证准入。

Temporary以XY0及target DPI转移，最终typed terminal因此走same-DPI；owner density/mode、单次Adjust、root saved-child count/copy、全source straight及后置row/set opacity顺序不变。Sole empty单saved-child direct owner在mixed DPI及inverse Adjust下仍copy black/A0，区别于Ruler/Shape独立cached mixed-DPI no-write的white/A0。空direct owner仍参与Text root归一化；无public symbol/layout、native schema或UI默认变化。

静态依据为PaintMan ASM105231–105250的440500强制62F4A0 temporary，926091–926143的carrier/target WH/depth/DPI及owner Common DPI，926153–926198的Transfer后Scale，926232–926305的fine-step request、重绘及temporary XY0/DPI交换还原，2918104/2918292/926840–926928的三family 62FC10和child顺序，666701–666792/789139–789195的forward量化和inverse/raw block，675579–675631/675665–675676的saved LC gate及target材料，794418–794425/794592–794595/789408–789547/962835–962876的curve step、采样、LC顺序/resolve，667731–667745的cap细分，793629–793634/792117–792326/970029–970119的横边inclusive cleanup与AA2 resolve；rcwCmn ASM74779–74796/74877–74976/75598–75613/76830–76846/115689–115696认证matrix scale/inverse/point/bounds及signed raw平移。

专项paintman_line_reference_dpi_contracts覆盖三family、owner32/64、四alias、两quality、幂/非幂比例、NULL/translated converter、S24/S56 literal、负坐标/page/tile裁剪、saved profile、元数据隔离、CEL/DGA、scalar/Adjust/empty-copy/Text root和真实row、隐藏/null完整准入、target/累计资源、首块/最终blank allocation取消及私有consumer隔离。macOS arm64专项通过58538项CPU检查，28项focused source/primitive/bit-profile/Preview/Adjust/print suite全部通过，命令见英文合同。未执行原版runtime、widgets、Windows、打印机、真笔或鼠标。

## Paint与Select参考源DPI重绘

显式 `Platform`  LightTable profile在既有Line/Face/topology/material/numeric/resource证书内准入Paint212与Select208 owner32/64，owner及target DPI须有限正。Normal1和AA2均重绘fresh document-sized actual target32。几何复用[Line/Temp profile](#line和temp参考源dpi重绘)的逐步S、NULL或affine M、inverse bounds和缩放raw ownerXY；owner WH及child raster-only Common不选择temporary。四Pure/Vert LC和两Face alias保持准入，逆child内全部saved Face正序；Normal1/AA2保留各自LC顺序、scratch/flush和resolve。None/model、ordinary display、stored Shape、print、generic Paint/Face及bit consumer仍有独立证书。

Reference材料在解压前query证书和实际writer中均按以下binary64阶段读取global sample，包括zeroXY的NULL几何路径：

```text
k = b64(1 / S)
aaStep = b64(sampleFactor * k)
queryStep = b64(1 / aaStep)
rawQuery = floor(b64(globalSample * queryStep))
```

Gradation query不减ownerXY，也不改保存的轴。OwnerDPI140/target144时，S为0x1.f1c71c71c71c7p+3，queryStep1为0x1.f1c71c71c71c6p+3，target x18因此查询raw279；代数x×S错误得到280。Opaque red→blue窄轴279…280在(18,12)的Normal1 source为(255,0,0,255)，AA2为(127,0,127,255)，直接区分reciprocal round trip。

Texture保留第二套独立变换。任一raw owner坐标非零时，N=Scale(1/16)×CalcInverse(M)，再按N×T组合保存的材料inverse T；0.0625为固定常量，不能换1/S。ZeroXY不加N，但queryStep仍沿上述阶段。完整matrix后cursor向零截断，再repeat/clamp。仅在理想实数下，非零XY N的diagonal为S/16、translation为−ownerXY；逐步matrix运算仍权威。

证书内repeat2×2 Texture为red,green / blue,white，origin128/128、scale128。Ratio2/XY0在(8,6)两quality均green；XY(4,0)在(10,6)为Normal1 white、AA2(127,127,255,255)，(13,6)两者blue。仅ownerY从0改1，(8,6)由green变red，证明非零converter对两个Texture轴均激活额外scale。Ratio0.5在(32,24)有对应green→red控制；ratio1.5/XY(4,0)在(16,10)为white或同AA2蓝白平均。Raw/compressed source1/32/64均走actual target32材料路径。

Opaque red→blue轴128…384在ratio2/XY0的(8,6)为Normal1(127,0,127,255)、AA2(119,0,135,255)；XY(4,0)的(10,6)为(63,0,191,255)或(55,0,199,255)。Ratio0.5/XY0的(32,24)为(127,0,127,255)或(125,0,129,255)；ratio1.5/XY0的(11,8)为(119,0,135,255)或(113,0,141,255)。几何缩放与材料query相位因此是独立阶段。

仅private reference context在joint Line、Face validation与Router量化中放宽非affine S。Reference Router先存k再sampleFactor×k，NULL几何仍NULL；target32、1x/2x、无fine、nonaffine origin0、有限派生matrix、signed32 rawXY×16、raw/fixed-point和curve-step1…INT_MAX继续必需。Face-only及empty仍走joint deferred program。完整隐藏图/材料/query、coverage0 Texture尾query、共享source/snapshot、完整target backing、重复准备及前序owner全部在Texture展开前准入；最终空白块仍检查溢出和取消请求，缺carrier在完整准入后安全拒绝。

Source保留Paint212浓度预处理及Select density/mode；最终以target DPI和XY0转移，单次resolved-cache Adjust、root count/copy、全source straight和后置row/set映射保持既有顺序。Sole empty单child在mixed DPI及inverse Adjust下仍copy black/A0，包括edge块；空Paint/Select亦将真实Text root从raw(137,145,154,127)改为straight(18,34,52,127)。CEL/DGA字节、runtime extent、不可变snapshot及history不改，无public symbol/layout、native schema或UI默认变化。

静态依据为PaintMan ASM2918166/2918229/926840–926928/966112–966132的joint producer及child/Face顺序，105231–105250/926091–926305的共同target32 DPI context和temporary转移，668607–668760/675579–675592/671773–671826的raw gate、target材料及保存gradient轴，794411–794415/794619–794621/789947–789956/967921–967942的reciprocal query，702187–702243/789231–789251/2911537的NULL/affine Texture及固定1/16，702286–702364的cursor截断/repeat/clamp；rcwCmn ASM76962–76969/76718–76748/75511–75530认证matrix乘法与point转换。PC53/binary64证书不证明原版runtime FPU状态或完整像素一致。

专项paintman_paint_reference_dpi_contracts覆盖双owner/depth/quality、六alias、Face-only/mixed、缩放/负坐标/256边几何、child顺序/元数据、独立gradient/Texture literal、DPI140倒数判别、raw/compressed source1/32/64、CEL/DGA、scalar/Adjust/empty-copy/Text root/实际row、隐藏/null完整准入、解压前及累计预算、最终blank取消和generic/None/print隔离。macOS arm64专项通过1926项CPU检查，38项focused source/Face/Router/Paint/material/Preview/Adjust/print suite全部通过，命令见英文合同；未执行原版runtime、widgets、Windows、打印机、真笔或鼠标。

## 几何与 CPU 读取

`light_table_matrix()` 依次执行源中心扣除、等比缩放、旋转、目标轴镜像、目标中心与 offset 平移。位图中心为整数 `width/2,height/2`；原生 CEL 使用连续长度元数据。Identity 跨 DPI 仍逐像素 1:1；set pivot 只参与移动和对齐，不增加渲染平移。

`60FAB0` 变换四角，每条 AABB 边通过 `legacy_rt_double_to_int()` 转整数。`610910` 与请求及源尺寸求交，再读取 `(destination_x-bound.x,destination_y-bound.y)` 的准备源。放大多出的区域保持透明，缩小裁掉原缓存，镜像只改变边界而保留存储像素顺序，旋转改变边界和读取起点。该 CPU 路径执行有界原样读取，不执行逆仿射采样。

完整灯箱本体 `60EB70..614A00` 中，备用字段 `+14/+18` 有初始化、消费、失效和销毁，未恢复非零生产者。HiQualityRotateImage 刷新目标 `60EBE0` 在原 PE 中为 `RET`。独立的 `6120E0` 辅助路径分派 CameraFrame 和 VanishingPoint。

完整与 damage 字节渲染共用行内核。稀疏页面只生成与准备源 backing 相交的文档图块，在分配前累计核算全部行范围，包括逻辑透明区。旧大图显示适配消费这些图块；单点取色保留 alpha。

## Typed 合成

生产 32 位行/集合公式为 `preview_reference_behind()` 和 `preview_cache_behind()`。集合 RGB 的补色已经包含 alpha，因此缓存合成不再次乘源 alpha。

`light_table_reference_behind64()` 接受准备后的字节源，公开内部 target64 分支。第一道目标门读取 green WORD 的高字节，`G>=65280` 跳过，对应深度分流前检查偏移 3。SeeThrough 把缩放后的源 alpha 和 RGB 左移八位，以 65535 为最大值做补色合成，不能替换为乘 257。关闭 SeeThrough 时，所有颜色模式都使用 `q=((A8+1)*D)>>8`、`w=q*q/255`、`C16=65535-(255-C8)*w` 和全 alpha；`D` 仍为 `rtMulDiv(percent,256,100)`。

`light_table_cache_behind()` 按源缓存深度分派。同深度 64 位使用完整 WORD 补色合成，RGB 不乘源 alpha。混合深度在每块初始目标定位后，像素步进与目标行跨度都沿用源布局。Source32 写 target64 使用四字节步进与 1024 字节行跨度，可能修改半个像素或物理半行，不是普通 word blend。Source64 写 target32 仅在整个物理跨度位于拥有的目标图块内时准入。缺源块跳过目标分配；存在的块先分配目标，再执行 alpha 门。结果始终是私有 COW 候选。

## 资源与证据边界

场景按[资源核算](resource-accounting-contract.zh.md)检查行数、原始坐标范围、像素数和缓冲区大小。CEL 准备阶段计入临时表面和结果所用空间。密集预览与稀疏输出分别核算。缓存转移在修改前计入源、目标和候选缓冲区。输入无效、运算溢出或分配失败时，旧场景和输入光栅仍可使用。

缺位图块的安全准备、候选发布和资源限制属于重建策略。Raw source64 adopt 的字节重解释不属于准备后的 BGRA32 profile。Text字体生成沿上文显式profile；未支持的owner profile、GL辅助、UI/UX与平台输入各自遵循独立合同。主机 libm 与 binary64 运算顺序不证明完整 x87 像素一致。公开 C++ 消费者需重编，CEL/DGA/PFF 格式不变。

Focused headless 构建与 CTest 命令见英文合同。行为测试以静态推导 literal 和合同验证重建程序，不执行原版、不控制鼠标、不访问实体数位笔，也不验证 Windows。

同一显式[Line/Temp LAYP打印分派](text-font-backend-contract.zh.md#line和temp的layp打印分派)完整准备证书内cache，再省略普通Line/Vert转移；Temp保留彩色normal1 LC。活动child不门控这些family，隐藏/null完整准入、actual32/64累计成本/取消、DPI默认skip、单次Adjust和实际QImage/字体能力分支不变；Paint/Select/Ruler/Shape另用下文活动身份/RTTI门控。

[Paint/Select/Ruler/Shape LAYP打印门控](text-font-backend-contract.zh.md#矢量layp选择与raster转换)准入既有actual32/64 cache证书，安全分支完整准备后省略转移。活动选择无效或mode4矢量child因native RTTI不能生成Raster plane，在cache-null/visibility前拒绝；材料/隐藏完整准入、累计资源及取消保留，General灰度、Temp彩色、Text与Frame终端独立。

[有界NotPrint span](text-font-backend-contract.zh.md#notprint保留原始source索引)按完整owner family选择输出，保留原索引及完整Adjust绑定；排除证书内vector仍准备cache，排除Text不生成字体，排除Frame不创建plan。完整列表membership明确属于原版首项循环的现代安全修复，CPU/实际QImage共享成本、取消和保留owner的Color/LAYP终端。
