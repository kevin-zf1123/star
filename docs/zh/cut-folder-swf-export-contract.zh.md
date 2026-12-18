# CutFolder 直接 SWF 通道导出合同

`export_cut_folder_swf` 与 `cut-export-swf` 为所选通道的已展开 CutFolder 组生成完整矢量电影。几何、材质遵循[单文档 SWF 合同](../swf-export-contract.md)；本路线按 CF06 entry 连续导出，不使用 [Score 时间轴合同](../score-swf-export-contract.md)的原始 label 缓存。[英文合同](../cut-folder-swf-export-contract.md)为权威，本文是阅读镜像。

## API 与原版 profile

```cpp
std::vector<CutFolderSwfResult> export_cut_folder_swf(
    const CutFolderRoot&, const std::filesystem::path& output_root,
    std::uint32_t channels,
    BatchImageCodecs = default_batch_image_codecs(), std::stop_token = {});
```

调用者提供已展开 root，并保持其稳定直到返回。导出器在 codec 回调前快照全部组索引和输入路径，再读取素材并发布电影。Root metadata、内存 CF06、素材及其历史继续由调用者拥有；导出器不展开或关闭 root。

本项为原版直接矢量 mode2 通道路线，四个依赖 Score 的 gate 均关闭：`RegistedScore`、`EnableScoreLayer`、`CoreRETASScore`、`ScoreImage`。这是可执行原版分支，不是原版 dialog 默认 batch profile，原版 `CoreRETASScore` 默认为1。API 不暴露这些 gate。后述package接入外层MN6/MNG、model binding/SXF及关联TSF生命周期；ScoreImage仍分开保留，Score过滤已由package选项接入。电影生成成功不代表这些阶段完成。

kind1 接受 mask bits1/2/4/8，按此顺序访问所选通道，并保持各缓存组顺序；mask0 不选任何组，其他 bit 拒绝。kind2 即使收到 mask0 也强制 channel8。`-LO`、`-BG` 等名字附加 flags 不改变 kind2 child 的通道。

| 通道 | 源集合 | 输出路径 |
| --- | --- | --- |
| 1 | Layout | `OUT/<Cut>/-LO/<raw group basename>.swf` |
| 2 | BG/common | `OUT/<Cut>/-BG/<raw group basename>.swf` |
| 4 | Key | `OUT/<Cut>/-Key/<raw group basename>/<raw group basename>.swf` |
| 8 | Inbetween；全部 kind2 组 | `OUT/<Cut>/<raw group basename>/<raw group basename>.swf` |

`-LO`、`-BG`、`-Key` 是路径组件。mode2 直接使用原始组 basename，不运行 raster 命名 helper 的 `Layout→LO`、`BG` 或数字 CEL 规范化。每组结果含 channel、source folder、movie path、generated、bytes 与实际帧数。

## 序列与序列化

按 CF06 物理索引顺序访问每个已存 entry，包括重复 filename。已存 filename 提供素材路径；number 和 position 不选择、排序或去重帧。缺失文件或成功解码但没有可见 exact Line/Paint 根的文档不产生帧，也不清空先前 placement。每个合格根产生一帧，有效空几何也算；重复 CEL 重新载入、重新定义，不使用 CEL 缓存。

首个合格文档按 Frame 框初始化舞台，保留 signed 整数半宽/半高截断。后续文档保留舞台，各自计算 Frame origin、owner DPI 与 scale。每个后续有效帧先删除旧 placement，再定义全部合格 child、放置 character 并 ShowFrame。电影采用白底、固定12 FPS，头部只计实际输出帧。没有合格根则没有电影，保留已有文件。每组局部 character 从零起算，对齐原版正常完成导出后的编号，不复现失败留下的全局计数器状态。

素材经传入 `BatchImageCodecs` 解码，导出器读取矢量 archive，不渲染素材像素。Raw graph 选择、child 顺序、材质、ID 空洞、位宽、数字换算及不安全引用拒绝遵循共享序列化合同。

## 安全、发布与失败

源快照、路径准入和计费与 Score 时间轴共用。保护 root metadata/management、model 绑定、每个已展开 CF06 与全部索引素材，包括未选通道。在首个 decoder 前，全部候选输出与完整源集合比较。执行直接文件检查、祖先 symlink 拒绝、hardlink 身份检查、取消及发布前复查。路径使用有界原生 ASCII 域，保留既有 `/tmp`、`/var` 系统别名例外；并发文件系统修改不在保证内。

完整生成一组后才创建目录并原子替换文件，保留已有目录和无关内容。没有输出电影时不新建目录，已有文件也保留；这有意区别于原版 `NoCreateNoImageFolder`，后者按原始 CF06 entry 数量判断目录创建，不按最终有效帧数判断。现代 decoder、序列化、资源或发布失败会停止调用，保留当前组先前输出与前面已完成的文件；不复现原版普通错误记录后继续并保留部分 tags/全局 IDs 的行为，也不提供整目录事务。

所有组累计核算元数据、读取、解码后的文档、遍历、序列化和输出。每组检查索引数量和影片的 16 位帧数。舞台正固定点范围、分段、图、样式、坐标和字符 ID 由共享序列化器检查。各图像编解码器检查自身的数据格式。

## CLI 与验证边界

```sh
build/macos-arm64/paintman_process CUT/CUT.mn6 OUT cut-export-swf \
  --swf-channels 15 --model-root 'C:\ScoreCut' \
  --mn6-label-hex 41 --mn6-label-hex 41 --mn6-label-hex 41 \
  --mn6-label-hex 41 --mn6-label-hex 41 --mn6-label-hex 41 \
  --mn6-label-hex 41 --mn6-label-hex 41 --mn6-label-hex 41
```

必须提供 channel mask、model root 与九个已接受资源 label。`--model-location native-path host-path` 和 `--cf6-image-extension ext` 可重复；未指定 extensions 时使用可读 codec 的扩展名。CLI 载入 MN6/MNG、展开全部组、运行 const 导出器并显式关闭 root；Load/Close 保留现有 thumbnail/CF06 整理写入。JSON 返回 `operation`、`movies`，输出路径会转义。拒绝 `-`、重复单值参数、未知 mask bit 及其他 operation 的参数。

静态证据为 PaintMan6.6.0.0 x86 exported ASM：`684D40`1068313–1069393对应素材顺序、通道路径和 mode2 分派；`6891D0`1075182–1075335对应 Frame 初始化和每 CEL 帧；`6857D0`1069878–1070185对应通道顺序及独立 wrapper/sidecar 阶段；`6813D0`1062896–1062922对应四 gate 的 source-list 准备。rcwCmn `operator+=`62493–62600、64151–64189插入目录分隔符。原版普通错误继续路径为1068797–1068863、1069171–1069204；finalizer ID 清零为1354099。

focused 测试比较独立组合的完整序列字节，覆盖不同 owner DPI、无 cache 重定义、missing/non-vector跳过、有效空帧、全部通道路径、kind2、重复/乱序CF06、输出/输入别名、取消、组内及后组失败，以及实际生产 CLI。共享序列化器同时保留 Score 时间轴与单文档专项。仅验证重建 macOS CPU core/CLI；不运行原版、SWF 播放器、Windows、UI/UX、数位笔、鼠标控制或设备。

## 新建直接 SWF 输出包与 CoreRETAS sidecar

`export_cut_folder_swf_package(root, OUT, options, codecs, stop)` 接通原版 mode2 外层，`ScoreImage`保持关闭，两个Score过滤可显式开启。options 显式指定 channel mask、`export_whole`、`core_retas_score`、`no_create_no_image_folder` 和输出 CUT 的 Win32 native model root；源路径从已加载 root 取得。API 的 ExportWhole=false、CoreRETASScore=true 对应已恢复的构造默认值，CLI 要求三个布尔值均显式传入。`OUT/<Cut>` 必须不存在；原版销毁替换旧 CUT 的分支不在本安全范围内。

仅发现源根直接、可见、普通 `.sxf` 文件，扩展名忽略大小写，保留 host 枚举顺序，不递归、不排序。原版使用 Win32 枚举及 Hidden 属性；portable 适配另将前导点名视为隐藏。所有路径、原始 SXF 字节和根数据在 image codec 回调前冻结。可解码 Score 进入 TSF 列表；格式损坏者记录 load_error，仍逐字节复制。不会调用 Score SaveAs、解析声音绑定、重编码 SXF 或修改历史。现代调用固定一份枚举列表；原版复制阶段另行枚举。现代枚举/读取错误停止；原版枚举 catch 保留前缀，shell copy 失败可能被忽略。

全部电影先私下生成。输出目录按源 CF06 原始 entry_count 门创建：no_create_no_image_folder=false 时通过Score group门的组均建目录；true 时仍为正 count 建目录，即使最终没有任何 frame。零 count 省略；成功电影总有目录。原有 channels-only API 继续使用“有电影才建目录”的策略。

输出 MN6 使用 native runtime clone：version0100、kind2、fresh field54=1、selected model0；保留 Root 文本、field34/38、纸张、全部 category/child 及 pencil group/stroke/point，走现有 native save profile。category 名保留已加载 runtime 值，不重新套资源标签。ExportWhole=false 只把长度6..9置正零/unit1，保留其 reference DPI bits；其余纸张字段不变。pencil canvas/坐标宽度遵循 native serializer。MNG tag1/2取 Frame 长度4/5在main DPI下的像素，tag3截断 DPI，tag4保留field38，tag5..8为text04/10/28/1c；SWF 12FPS不覆盖根 timing。

Model 保留记录与 external binding，不复制 image payload。源根的大小写无关 substring 命中走原相对路径/Remake 算术。候选存在性在电影/目录生成之后、SXF复制之前判断：存在的新电影或目录保留重绑，缺失者仅清空 binding；空 relative 表示新根本身。portable 范围接受新根内候选和有已知 host identity 的未变 external 路径；含糊的跨盘/父目录重映射拒绝。最终 MN6 再以普通 native relative path 规则保存。

CoreRETASScore 开启时，每份可解码原始 Score 在输出 CUT 中使用原 basename 改 `.tsf`。`make_tsf_swf_sidecar` 消费原始 Score 与输出根关联：Frame宽高、截断DPI、经输出MN6 Save/reload投影后的text04/10、Score FPS/Scene/Cut/direction/Derived holds；CAM中心与anchor先做整数 width>>1、height>>1再转double。folder段保持空字符串、零metadata/tail。

新输出组只有SWF。Flash descriptor flags0x22不满足image registry的required0x10，所以SWF不进入CF06。package投影计划目录的kind2展开：精确根级-Key整棵跳过；按既有reserved rank和ASCII忽略大小写fallback排序；至少一份TSF时，每个admitted组在展开阶段创建空CF06。无成功Score则不创建输出CF06。TSF计数和填充均跳过精确-LO/-BG，item_count=max(L+1, eligible_groups+1)；空组反复覆盖item1.name且不推进ordinal，最后合格组名获胜，其他item保持构造名称。children/path/metadata/tail仍为零。默认名称保留byte-prefix wrap，包括4993..5018再次成为单字母。不添加SWF metadata reader或臆造child尺寸。

第一份image decoder之前登记metadata/movie/SXF/TSF、file-directory冲突与native大小写alias；派生空CF06目标在电影准备后登记，全部目标在首次发布前检查。全部字节准备完才建目录；发布顺序为电影、MN6、MNG、原始SXF、输出空CF06、TSF，逐文件atomic并复查源identity。后续I/O失败保留完成前缀和目录，不回滚；准备阶段生成/验证/取消失败不发布。存储和工作量跨组累计。SWF、SXF、TSF 和各图像编解码器检查自己的字段和缓冲区。

CLI 在原有 load/model-location/image-extension/九个资源标签参数之外，使用 operation `cut-export-swf-package`，必须传 `--output-model-root 'C:\Output\CUT' --export-whole 0 --core-retas-score 1 --no-create-no-image-folder 1`；其余完整命令见[英文合同](../cut-folder-swf-export-contract.md)。JSON增加directory/mn6/mng及scores列表，每项含source/path/可选tsf_path/load_error。源root load/expand/显式Close仍保留既有housekeeping；export返回后不持有待保存的输出owner。

原版静态依据：4CD350（333165–333343）clone及metadata；4C52C0（319544–319589）不复制field54；4CA750（328689–328934）model重绑；6857D0（1069996–1070100）margin/metadata/SXF顺序；680FF0（1062538–1062615）gate及命名；4F9FB0（406929–407795）关联/投影/释放；4CCE40（332708–332774）及4C8A20（325855–325879）空CF06默认及Open写入；4CD890（333852–334075）kind2展开排序；684D40（1068582–1068599）原始entry_count建目录门；rtwUtl16540–16580默认名称wrap。

专项覆盖valid/malformed SXF原字节、发现、model存在性时机、metadata/margin/pencil/category、独立空CF06 literal、关联TSF字段/holds/空item、sidecar off、回调快照、取消/codec失败/fresh及命名拒绝和实际CLI。TSF专项从独立literal模型扩展关联字段，检查默认名称wrap及资源边界。仅执行重建macOS CPU core/CLI；无原版、Windows、UI/UX、设备或CoreRETAS导入渲染验证。普通栅格worker的ScoreImage页输出使用独立的[页导出API/CLI](../score-page-export-contract.md)；mode2的page-SWF编码器要求由下述负边界排除。

## 直接通道的 Score 白名单

package的`registed_score`/`enable_score_layer`默认false，保留前述兼容profile；CLI新增可选`--registed-score 0|1`/`--enable-score-layer 0|1`，沿用原版Registed拼写。任一过滤开启时，即使CoreRETASScore关闭仍准备Score列表；列表为空或全部SXF加载失败时，两过滤均绕过。Layout/BG的channel1/2始终不受过滤；kind2仍强制Derived/channel8，包括名为-LO/-BG的组，不套用TSF独立的reserved排除。

Key/channel4消费Primary，Inbetween/channel8消费Derived。group basename与runtime row name按ASCII忽略大小写匹配。EnableScoreLayer只取每份Score的首个同名row，再跨Score对field非零取OR；同一Score后续enabled duplicate不能替换首个disabled row。不通过则在mkdir/decoder前跳过整组，result报告filtered=true/generated=false/bytes=frames=0。

RegistedScore按每个CF06 entry的非空runtime number，在所有Score、所有同名row、所有frame的raw label中做ASCII nocase字面匹配，不读field、marker或hold，不使用group数字flag，不解析数值，所以001与1不同。label取首NUL或完整8字节；原版12字节内存cell后两字节为零padding，wire cell extension被Seek跳过，不延长label。raw label中的CR保持原样，已加载CF06 number中的CRLF不与其自动归一。

两个谓词独立，可以由不同Score分别满足。group门先于原entry_count建目录门，entry门先于image decoder；被过滤entry无frame，但原始正count仍可留下空目录。输入路径和双bank在codec回调前冻结，继续累计资源收费。比较域是现代有界ASCII profile：被扫描bank的全部row name走native ASCII archive投影，匹配行的raw label前缀和候选CF06 number须ASCII；非ASCII比较输入在发布前拒绝。只供TSF分支使用的非ASCII文本仍遵循其既有合同。

filtered只表示整组拒绝；已准入但无剩余frame的组保持filtered=false。CLI movie JSON增加此字段。后续TSF/model binding只看到通过group门产生的目录和电影；SXF原始复制仍包含全部可见发现文件。

原版静态依据：684D40的1068503–1068546/1068662–1068711分别为group/entry门；6815C0的1063115–1063146与4F73E0的401745–401793为first-row field；681620的1063160–1063245与4F9470的405589–405657为raw-label白名单。旧逆向笔记称“collision checks”已被实际caller/consumer纠正。4F6AD0的400624–400644读取marker+8byte并Seek扩展；4FCB80的411547–411551及rtAlloc/VirtualAlloc路径证明12byte cell零padding。

专项覆盖四种flag组合、bank与跨Score独立条件、first/all duplicate、marker0/8与disabled row、前导零、大小写、完整8byte/NUL尾/wire extension/raw CR/空number、无Score/全失败、kind2特殊名称、原count目录、回调快照、decoder次数、sidecar交互与真实CLI。仅重建core/CLI执行，继续排除原版、Windows、UI/UX、真笔、鼠标与设备验证。

## 原版 mode2 ScoreImage 的 writer 负边界

原版mode2 ScoreImage不是缺少page-SWF编码器。在随附registry中，页面成功到达普通Save时没有兼容writer，不产生文件。此结论仅限当前mode2 caller与已安装descriptor，不表示整个ScoreImage函数恒定成功或恒为空操作。

6857D0将mode2扩展名固定为PE地址0x9E7370的C字符串swf（ASM1069520–1069533），1070172–1070185传给6824A0。后者遍历已加载源Score，以源SXF basename在输出CUT中命名单页name.swf或多页name_1.swf起（1064752–1064764、1064931–1064980）。普通Save 445560调用443B90（111484–111489），查询7522B0(path, category=1, required=0x20)（109164–109175）。

descriptor筛选要求category与flags交非零且required bits完整（1399851–1399857）。随附Flash flags0x22（Flash Win32）缺category bit1，虽然包含0x20仍不能命中。无descriptor时443B90在109289–109302返回0，不进入image/plugin写入；445560恢复旧path并返回0（111490–111504、111710–111711）。6824A0忽略结果继续页循环（1064977–1064989）。直接矢量movie writer是另一条有效路线，不消费该raster页文档。补bitmap SWF、改PNG扩展名或直接调用Flash都是新造路线，不能称为补齐此原版缺口。

保存前原版经501210取得page bounds，创建32位bitmap、504530白填并绘制，再封装为144DPI的10000100 raster document（1064767–1064850、424999–425054）。681120按bottom-up行复制并裁右/下边，强制alphaFF、直接复制BGR（1062744–1062804）；header title/episode来自源Score关联，不是输出clone根。准备步骤不证明page文件可成功写出。

5001A0只初始化doc与三字体，未写print +38/+3C（418131–418209）；ScoreImage未走普通打印的设置赋值，随后直接读这些字段分页/定尺寸（418316、420069、1064735–1064766），原PE指令已确认未初始化域。因此不能恢复为固定6秒或AllFrame=false默认，字体/GDI/分配等错误也可能早于Save，不能简化为整个函数无条件成功noop。

当前package保持ScoreImage关闭；此随附mode2 writer不要求生成page.swf。兼容扩展名下的普通raster worker ScoreImage使用独立的[页导出API/CLI](../score-page-export-contract.md)，具有显式布局输入与便携字体renderer，其Qt输出不构成原版GDI/font golden。mode2边界基于静态ASM/PE字节，原版runtime、UI、Windows与设备验证仍在范围外。
