# 应用偏好

应用独立于文档持有偏好。编辑菜单的“偏好设置”提供新文件命名、关闭时保存、CEL 压缩、撤销次数、工具单位、上色检查、复制粘贴、滚动和纸张预设；“笔压设置”打开共享曲线编辑器。关闭对话框不改文档内容或历史，唯一例外是实际改变撤销次数会清空已有 Undo/Redo。

## Native 存储与 Qt 适配

`ApplicationPreferences` 是以字段名索引的 map，值为 `variant<int32_t,uint64_t,double,string>`。`default_application_preferences` 接受调用者提供的 VM 目录和分配比例；`load_application_preferences`、`save_application_preferences` 接受显式根目录和 `NativePreferenceEncoding`。

普通 `PrefInfo` owner 包含 58 个字段：37 个 i32、两个 double、17 个 packed64 颜色和两个字符串。数值使用已有 BE PFF codec，字符串经过显式代码页桥接。缺失或首匹配宽度错误的字段保留传入值；布尔式整数和浮点值在加载时保持 raw，消费者独立执行准入。保存子集仅覆盖该子集，通过 [NativePreferenceHost](native-preference-host-contract.zh.md) 保留未遮蔽记录。未知键和错误 variant 类型在打开输出前拒绝。

PaintMan 默认选择 `QStandardPaths::AppConfigLocation/Preference` 和代码页 65001；环境变量 `PAINTMAN_PREFERENCE_ROOT`、`PAINTMAN_PREFERENCE_CODE_PAGE` 可覆盖。存在 pending 值时禁止切换编码。导入原版目录必须明确选择其 ACP。

`PreferenceSettings` 把已知标量键映射到 native owner。实际 GUI 路径包括现有 Brush/Airbrush、Eraser、选区、几何、填充、线条修正及滤镜控件，以及应用颜色、Recent、Chart A–E 路径、文字默认值、矢量标志和打印设置。活动 80 色色板使用 typed native loader，并把当前集合写入 `Data/ColorPalette`；额外命名集合及布局仍是现代 QSettings 状态。schema 中存在字段并不创建缺失工具或消费者。

native owner 不存在时，适配器可读取已有 QSettings；首次发布先导入该 owner 的已知旧字段，再覆盖编辑值。native owner 存在后，缺失或宽度错误字段使用调用者默认值。现代窗口布局、未支持键和命名色板集合继续使用 QSettings。没有调用 `configure_native_preferences` 的嵌入程序保留 QSettings 适配。

GUI 编辑暂存在内存。工具停用保留既有保存边界，应用关闭还收集活动工具值。`flush_native_preferences` 按确定的路径顺序逐叶 Close，每个文件独立原子替换。失败保留尚未发布的值供重试，先前成功的叶继续有效；整棵树不是单个事务。偏好准备和 flush 成功后才发布文档窗口的关闭批准标志。偏好 Apply 先准备数值再写出，Cancel 丢弃草稿；笔压编辑器采用下述独立 live 生命周期。

## 消费者

`next_document_name` 生成 `NewFileName + %04d`，保留有符号编号格式。`IncrementFileNumber` 非零且编号小于 9999 时递增，零且大于 -9999 时递减。GUI 新建画稿使用该名称并更新编号。

画稿、摄影表和色表各自维护历史。直接调用内核时，默认深度为历史容器的 `max_size()`。Qt 桌面对三类文档应用 `UndoCount`，默认 10，非正值按零处理。改变深度时清空撤销与重做栈，同值设置保留历史。深度为零仍可提交编辑。复合编辑先收集子操作，再按顶层深度裁剪。Qt 偏好对话框在改动深度前取消活动的画布手势。`UndoTime` 控制延迟填充分组。Studio 另设 `--history N`。

`encode_offscreen` 接受 -1 到 9：零输出 raw tile，非零原样传给 zlib。`encode_cel` 和 `Document::save` 接受可选压缩级别；显式级别还会重新编码未改变的已建模光栅段，省略参数则保留既有 canonical 保存策略。GUI native Save 使用 `CelCompressLevel`，默认 6。非法级别在浮动结算和文件发布前拒绝。ExactRaw 保留原始字节路径并忽略压缩参数。`RETASv5Compatible` 使用 quality-preview 渲染器，在 key1/2/(4) 前写入整幅 key8 预览；DGA 仍省略 key4，版本仍为0100。不支持 quality 渲染时在浮动结算前拒绝，不用旧预览代替。ExactRaw 忽略压缩和 v5 参数。

所有 Canvas 共享一个 `PressureSetting`。Brush/Airbrush 每个 tablet 事件消费当前 LUT，mouse 使用 literal 1；宽度、透明度、repeat 和 release taper 继续由既有核心处理。数值、原生叶与外部文件见[笔压合同](pressure-setting-contract.zh.md)。

## 纸张预设

`PaperPreference` 保存名称、i32 单位、double 分辨率及十个 `Length`；`PaperPreferences` 保存集合和 i32 current。`paper_preference_base` 生成新建画稿所需的 BaseInfo。

`PaperCount`、`PaperCurrent` 位于 `PrefInfo`，从一开始编号的 `Paper1`、`Paper2` 等为子 owner。每项必须完整读到名称、单位、分辨率和十个 Length；缺失 owner 或缺失/宽度错误的必需字段使整项跳过。成功项压缩排列，current 大于等于成功数量时归零，负值保留为运输值。空集合恢复四个构造预设并选择 index 3。现代集合上限为 256。

PFF Length 是 **24 字节 LE x86 对象**：偏移 0 为 double 数值，8 为 i32 单位，12 为四字节 padding，16 为 double 参考 DPI。writer 将 padding 置零；它不同于文档 archive 的 20 字节 typed Length。加载保留原生赋值规则：单位 -2 和非正参考 DPI 保留构造值。其他标量使用 BE PFF envelope，名称使用选定代码页。构造名称不能由所选 profile 编码时，重建提供同几何的英文名称；这是本地化策略，不代表原版资源字节一致。

纸张页支持选择、复制、删除、名称、DPI 及十组独立的数值/单位/参考 DPI。控件显示精度不改变未编辑字段的原值。导入的 raw 字段在使用前保持运输值；编辑后的预设和新建画稿必须通过几何检查。重置恢复四个构造预设。

新建画稿提供自定义尺寸和已存预设，自定义宽高保留未编辑的24字节 Length。原版公开 New Cel 目录仅有11000800、11001000、21200000、10000100四类，只有最后一类启用32/64位选择。预设路径支持最大画框百分比、独立横纵画布比例和五种框位；有效 DPI 为纸张 DPI 除以百分比再乘100，比例只作用于单独舍入后的标准画布区域，不改变物理画框 Length；标准尺寸与每项余白分别按已有 native Length 规则转成整数像素，再相加。原始十个 Length 写入 BaseInfo 4–13；0/1 和 14/15 保存完整画布尺寸，2/3 保存余白内的整数中心。绘图层之后追加实际 Frame 层及 Origin 子项，不创建编辑历史。修改显示尺寸会切回自定义模式。非有限或负 Length、非正标准尺寸、不安全 DPI、溢出和过大画布在创建前拒绝。

## 已接入的 owner 与交互

普通偏好页包含文件/历史、绘图、显示/颜色、内存和纸张。指针消费者包括鼠标模式绕过压感、右键菜单或临时吸管、十字/隐藏/尺寸光标及序列循环。初始缩放和窗口尺寸联动使用选定屏幕的工作区；网格颜色/透明度、透明显示、画布/画框/原点叠加与定位孔进入实际Canvas。摄影表各bank可保留独立水平滚动位置。

LINE/CURV、Shape、Polyline、Gradation、Stamp已有GUI手势与native参数页，发布使用既有core、历史及保存重开路径。曲线控制点、形状旋转和椭圆渐变旋转保持独立阶段；临时吸管、取消和重入发布各自维护所有权。Magnet查询可见兄弟Line平面，端点优先于曲线投影，并保留半开bounds及等距取舍；power1/2/3对应raw半径32/48/80。手势冻结overlay分支是否启用，LINE/Shape在该分支即使命中失败也不尝试Magnet，Polyline则可回退磁吸；角度/比例约束阶段及CURV控制点绕过这些查询。PatternRect在已准入的普通32/64位光栅上累积方形线段遮罩，直接覆盖颜色并执行物理tile透明度清理。拖动 LINE/CURV 时先在私有一位平面绘制完整预览。对于光栅 DetailLine 目标，AntiAliasTempLine 选择画稿分辨率或八倍分辨率的临时平面。释放时独立执行选区裁剪和八倍目标写入。Shape 多边形预览使用旋转后的顶点。LineSmooth已有参数页和命令入口。Trace只保存五个派生字段，Wand只保存四个；这两个native override未调用选择基类的持久化函数，旧schema表中的继承字段总数不能覆盖实际指令证据。

LightTable读写集合/条目层级、policy、Center/Offset的24字节Length及单集合transfer owner。物理偏移按实际target DPI求值，未编辑对象保留原始字节；编辑后保存操作DPI，重载不跳变。非零3DInfo作为不支持的来源拒绝。Transfer追加具有独立身份的集合。主窗口采用44字节WINDOWPLACEMENT；各palette的Visible、Shade和RECT可首次导入浮动host，已有Qt列/标签布局优先于后续native导入，native通用owner仍从实际host写出。

公开NewPlane操作用实际所属层、该层上次成功类型、自动唯一名称、color0及bit count32覆盖载入值；实际平面深度继承所属层。Cancel保存backing默认值及已选择类型，但不接受名称/颜色编辑；切换类型时，尚未编辑的自动名称随之更新，用户名称保留。上次类型只属运行时，不进入CEL。NewLayer的九种公开类型接受不透明黑色LayerColor，缺失的MakeBorder保持缺失，不补造值。ToolMng使用factory_tools的34个单工具组，键后缀一基，索引零基；计数匹配才应用已存索引，不可用或非法工具安全回退SLRC，正常关闭保存固定布局。

浏览器接入FolderPath、一基BrowsePath历史、三种显示方式、名称/大小/类型/时间排序、倒序位0x1000、目录树可见性、分隔位置及详细列宽；重排保留当前路径。文件系统排序是可移植适配，不宣称Win32 locale比较一致。ColorLocator提供200/400/600/800/1200/1600百分比局部放大、坐标单位、自动跟随和坐标可见性；输入转发到捕获的Canvas，丢失抓取或切换目标会取消其交互。图像文件对话框可读取CEL/DGA key1及generic FF07缓存预览，普通图像回退使用可用解码器并检查表示范围；关闭预览在读文件前短路，Cancel也保留该开关。

浏览器缩略图任务在GUI线程冻结WriteThumbnail及默认导入DPI。关闭WriteThumbnail仍会生成缺失的generic预览；启用后尽力写入FF07，要求源文件未改变、任务generation仍有效，且没有已打开的dirty文档。替换保留支持的文件系统元数据，在暂存后复查源identity、字节及修改状态，跳过只读、symlink或多重hard link文件。该路线只读CEL/DGA已有预览。

MotionCheck的14个字段进入CEL/Score播放器、显示器选择、播放、空白/背景、voice显示及声音provider路由。CEL播放器先保存偏好再关闭，Close失败可重试；显示放大不改变缓存光栅尺寸。

RasterExport的148字段owner保留五个channel row。单文档GUI通过prepare_raster_export消费row0，再调用所选codec；初始尺寸来自画框Length4/5，而非含余白画布。RatioType选择源比例、4:3或16:9。设置与路径都接受后才保存profile，后续输出失败不撤销已接受偏好。活动row消费分类、TraceType/Value及主线换色；JointLine、独立Raster/Vector Trace及148-owner WhiteBack在原版此路径不消费，仅保真保存。ImageFileDlg的SaveFileWhiteBack是另一个实际策略，不能与休眠字段混淆。

尺寸与分辨率窗口使用独立native owner。尺寸单位支持px/cm/mm/in；分辨率将非法单位归一为cm，并按原始比例收紧像素范围。可见物理尺寸、请求DPI及显式像素各自保存：关闭重采样恢复原始像素，重新打开只恢复原始物理尺寸，不重新推导像素。控件按单位精度截断，在对话框内验证后才接受；无效OK保留草稿，Cancel不改画稿。接受后调用既有原子geometry发布器并遵循其清空历史策略。

Data/LayerPalette/LayerViewHeight表示上方pane高度，不是行高。可切换图层/当前平面分栏，间隔12像素，native默认上pane高85；导入native字段且无现代布局选择时启用分栏，现代合并树仍可选。两pane复用既有编辑目标、显示、选择及重排操作；辅助功能树尊重下pane隐藏的model root。保存的是绝对高度，折叠的0也可往返。

Data/ImageFileDlg/SaveFileWhiteBack是图像文件框的接受状态。新框独立的临时选择初始为0；CEL/DGA禁用并清0，其他格式在AppColor/UseAlpha为0时强制白底，否则可编辑本次选择。接受时按实际目标后缀复核；Cancel不改该字段。Save As接受后写入每个文档的文件状态，后续普通Save复用它，不受全局值再次变化影响；Export写入临时输出请求。可见11001000生产色层抑制白底。Native StandardImage在normalization之前完成白底，继续排除Shadow。可移植合成从白底开始，并检查填充后的图块存储是否可寻址。ExactRaw与CEL/DGA保留原字节路径。

灯箱位置窗口以厘米编辑单个选中参考图。各轴独立实时预览，另一轴保留原始Length；取消只恢复偏移，不重新归一化角度、缩放或flags。确认和取消均保存窗口位置。五个对齐按钮使用画框Length4/5及缩放后的未旋转源尺寸；已有Length保留reference DPI，新偏移reference初值为0。窗口期间model发生变化时，禁止旧状态覆盖新编辑。

摄影表插入／删除帧窗口在确认后保存数量、插入方向和MoveOjects，再调用现有历史操作。当前表格单元提供临时光标，不置dirty、不新增历史；活动事务拒绝重入光标修改。插层先创建两bank的行，再按选择创建关联镜头子目录和CF06；无关联Score禁用并保存InsertCelLayer=0。后续文件系统失败保留已插入行，并刷新界面。

文件菜单的Flash导出使用当前Score关联，或选择的镜头元数据文件。Score路线消费ExportSwfFromScoreDlg，kind2强制Derived执行但保留inactive bank偏好。重建显式提供该Score命令；原版数值dispatch已核实，原注册菜单名称尚未确定。CutFolder路线消费ExportSwfFileDlg中mode2实际使用的通道、Score过滤、边距、空目录策略及CoreRETAS sidecar字段，并调用fresh-package导出器，保留其新目标要求与逐文件发布规则。可移植适配使用英文类别名和虚拟native根路径，不宣称原版资源本地化字节一致。

这些流程显式关闭已展开的CutFolder owner。Close失败时队列继续持有owner，在下一次相关命令或应用关闭时重试；重试不重复已经完成的导出。对话框或参数异常也会尝试清理，待保存CF06始终由owner持有，直到Close成功。

## 新建镜头文件夹

`FILE_NEW_CUTFOLDER` 在没有打开文档时也可使用。对话框编辑 `Data/NewPantCutDlg`、其 `AnimationPaper` 子项及独立 `Data/TitleRecord` owner 的草稿。默认48帧、4层、命名类型0，启用自动命名及创建摄影表，`ADDBGLayer=0`。文件夹名称使用四种[根命名格式](cut-folder-root-contract.zh.md#创建与命名)。可移植适配以用户主目录为初始位置，文件夹名接受最多251字节的安全 ASCII，为元数据扩展名预留空间。

纸张选项依次为按存储顺序排列的全局纸张、分隔项、自定义及20种固定像素尺寸：320×173、320×240、640×346、640×480、720×480、720×486、720×540、720×576、768×576、800×600、914×494、1024×768、1280×692、1280×720、1280×960、1440×1080、1600×864、1828×1332、1920×1080、2048×1536。初始尺寸取已存 AnimationPaper 标准框。选择命名纸张时复制其单位与 DPI，固定尺寸强制像素单位。DPI 范围37–1440；自定义尺寸将64–20000像素边界转换到当前物理单位，边界按厘米两位、毫米一位、英寸三位小数截断。输入的物理值可保留更多小数位。

AnimationPaper 按名称、单位、分辨率和十个 raw24-byte Length 的顺序读取，遇到首个缺失或宽度错误字段即停止，保留此前已载入的前缀。确认命名纸张时保留边距，将两个标准框的 reference DPI 改为确认值，ValidPaper 置1；像素标准框先按纸张原 DPI 换算。固定及自定义分支使用 type2 默认纸张，普通边距为零，保留 TV 边距。固定分支将 ValidPaper 置0，自定义保留载入值。创建只把十个 Length 投影到 BaseInfo4–13，保留 constructor 的页面、原点及图像字段。

标题历史有十条记录和 Fixed 标志。内层编辑器支持编辑、排序、添加和删除，操作保留在外层草稿中；外层 Cancel 丢弃全部编辑。有效确认后，非空标题在 Fixed 关闭时将首个同名记录移到首位，保留后续重复项；新标题插入首位并裁去末尾。Fixed 抑制自动插入和重排。该 owner 独立于其他 Cut 工作流使用的 NameRecord。

确认前校验当前自动名称、目标不存在、CP936 元数据及偏好编码。标题、集数、场景和镜头号各限255个 CP936 编码字节以适配 MNG；备注和纸张名保持 MN6 限制，同时受偏好记录32767编码字节的限制。无效输入保留在窗口内供修改。GUI 以 CP936 保存 RootInfo 字符串，并通过[显式元数据编码](cut-folder-root-load-contract.zh.md#runtime-元数据投影)读取；PFF 文本使用已配置偏好码页。目录/model 路径仍按 ASCII 准入。

确认后的偏好和标题历史先 flush，再创建文件。命令创建并显式关闭 kind2 根，在浏览器打开目录，然后按选项创建并打开关联 SXF。根的 `ADDBGLayer` 改变目录数量，目录标签仍从 `-BG` 开始；同一个值独立控制摄影表首层为 `-BG` 或 `A`。逐层原画/动画选项创建实际子目录，作为临时对话框输入。摄影表使用确认的帧数和层数、24 FPS 及原版默认显示参数。文件系统失败保留已确认偏好；根创建后的错误保留该根，并报告后续失败。

静态依据为 PaintMan `4C8DF0/4A1FF0` 默认值、rcwCmn `6CE4A0/6CDD80` 控件与纸张分支、PaintMan `41A510` 纸张顺序读取及 `4A15E0` TitleRecord。PaintMan 第58169–58227行确立先保存偏好、创建根、打开浏览器，再按选项创建摄影表的顺序。Qt 合同测试覆盖实际 MN6/MNG、目录、可选 SXF、Cancel、校验后修正及创建失败保留确认偏好。原版运行时对话框执行未验证。

## 浏览器、面板和对话框偏好

浏览器设置在确认时保存七个字段。新画稿使用当前镜头纸张、输出格式、图层类型和位深，并写入选定的 CF06 位置。遇到同名文件会递增编号。胶片视图保留 CF06 中的空位，LinkHScroll 将来源的像素偏移传给各胶片，由各自的滚动条限定范围。删除在用户确认后再次检查文件是否打开，并按设置移入废纸篓或直接删除。预览面板与当前序列共享缩略图和选中帧。原生文件过滤器从 1 开始编号。摄影表另存为时，若输入的文件名没有扩展名，对话框按恢复的过滤器补全。

窗口菜单在 WindowPlacement/PalettePlacement 下保存和恢复一份布局。十四种面板包括预览器、批处理和五个色指定表实例。默认布局使用 MDI 客户区和 Qt 窗口尺寸。BatchPaletteView 保存分隔线位置、当前集合索引和上次确认添加的步骤种类。空 BatchSet 初始化五个内建集合。面板支持编辑输入路径、输出设置和连续填充点，并调用批处理执行器。

镜头信息编辑文本、帧数和纸张预设，与新建镜头共享标题历史。进度、检查和制作指示使用独立的十项 NameRecord。确认进度时保存负责人和可选日期。检查记录追加状态、姓名、备注及时间。新增指示位于列表首位，编辑时保留原有编号和创建时间。根信息、工序及模型的用户文本使用根的元数据编码，SWF 包中的 MN6 副本沿用同一编码。可移植平台上的图像选择器为用户明确选定的外部文件保存本机路径映射。

摄影表自动填写逐层处理选区矩形。先清除标记并保留未使用的标签字节，再按帧间隔写入递增或递减编号。循环次数为零时填至选区末尾。一次操作生成一条单元格范围历史。手绘笔和橡皮使用各自的原生设置，笔迹保存在 FF07 Pencil 对象中。曝光编辑器将可见原画或动画栏映射为每层 32 单位、每帧 14 单位。

变换命令共用文档的浮动变换会话。来源画布处理平移、中心点、缩放及旋转手势，打开的视图显示同一会话的预览。确认生成一次复合编辑，取消恢复捕获状态。两种关闭方式均保存窗口左上角位置。创建阴影指定层时复用首个同类层或在最前方插入一个新层。操作保留上色平面，重建边界平面，并读取 CreateShadowLayerDlg 的浓度、接线距离及普通光栅层开关。Qt 设置窗口也可直接执行创建。

## 内存分配策略

PaintMan启动通过与偏好UI相同的native/legacy桥接读取VM字段。自动模式取总/可用物理内存较大者的50%；手动模式使用floor(total/100)乘限制到20..80的百分比；结果均限制到有符号32位最大值。自定义缓存目录有效时使用它，否则采用系统临时目录。修改后重启生效。

Bytes使用无状态allocator。至少8192字节的缓冲占用配置的resident额度，超出部分使用真实文件映射；映射前写实临时文件，POSIX立即unlink，Windows使用delete-on-close。分配失败不遗留计费，后备I/O失败作为bad_alloc传播，避免被调用者误判为坏输入。策略改变不破坏已有缓冲。inventory mutex内的metadata分配不调用global new-handler；未配置的core嵌入仍使用普通heap。

这是资源策略的可移植重建，不是原DLL分页算法的逐字节复现。allocator改变Bytes的公开C++类型，所有消费者必须重建。测试覆盖heap/mapping字节一致性、并发释放、策略切换、缺失目录、文件大小限制及new-handler重入释放缓存；真实磁盘耗尽和Windows/Linux映射执行尚未验证。

## 证据与边界

权威为 PaintMan 6.6.0.0 x86 的导出 ASM 。标量构造/读/写为 `42B3C0`/`42BB00`/`42BFB0`，`42B850` 不是默认构造。纸张锚点为 `419FB0`、`41A510`、`41A700`、`41BA10`、`41BC50`、`41BD90`、`435760`、`43B8F0`、`445220`、`638BF0`；RCRegKey Length 布局见 rcwCmn 120791–120813、123081–123094。撤销次数改变见 `44FB60`。

128 个根的统计包含未启用的工具和可选插件记录。AVI/MOV 压缩参数属于 PaintMan 不会调用的写入接口。在图像文件对话框选择 WCEL 文件即可编辑 SVD 导入设置。24 字节小端块包含 DPI 和四个有符号整数，依次表示按上色画框裁剪、显示画框、显示指示和抗锯齿。尺寸探测读取第 1 节。打开文件时，导入器按指定 DPI 生成 32 位栅格图。裁剪选项取上色画框的视口；显示画框会在画稿上叠加标准框、安全框和文件中的摄影框。显示指示会按保存的浓度叠加独立的指示图层。抗锯齿使用 4×4 子像素网格计算矢量覆盖率。文件预览、灯箱和批处理共用这条渲染路径。批处理和浏览器缩略图任务在开始解码前取得设置快照。

读取器支持普通笔迹和实色填充面。遇到包含喷枪或渐变面效果的主数据库时，导入会在发布文档前报错。相交面的通用拓扑和旧版 1.x 的曲线转换只得到有限验证。SVD 是只读格式。SaveRamPreview 出现在目录名称表中，尚未找到 PaintMan 文件对话框使用其索引 14 的调用。Windows Shell、实体数位板和显示器另作平台验收。

部分表面缺口在所选原版中不可达：New Layer公开目录正好九类，New Cel正好四类，均不提供Draw/Modify/Shadow创建。不能为了制造消费者把LayerColor、MakeBorder或Draw初始化颜色应用到普通Paint层。PasteToNewPlane在该host中休眠。三个PrefOhterIntroduction*不进入普通标量API，保存时保持未遮蔽。

Focused 合同覆盖标量/Unicode、错误宽度、纸张压缩集合和创建、GUI Apply/Cancel、native 工具保存、Close 失败恢复、压力像素、历史及保存重开；这些是本地 core 与 Qt offscreen 证据，不是原版 runtime、Windows 或实体数位板验收。公开方法和参数改变 C++ linkage/layout，消费者需要重建；PFF/CEL grammar 不变。
