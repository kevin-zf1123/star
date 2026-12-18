# Adjust 渲染合同

## 所有权与公开消费者

```cpp
Raster DocumentData::composite(int target_depth, std::stop_token) const;
Pixel DocumentData::composite_pixel(int x, int y) const;
Raster render_retas_image_base(const DocumentData&, int target_depth);
DocumentData prepare_raster_export(const DocumentData&,
    const RasterExportOptions&, std::stop_token);
class PreviewScene {
public:
    PreviewScene(const DocumentData&, const FloatingSelection*,
                 std::shared_ptr<const FloatingPreview>, PreviewOptions);
};
```

Adjust owner（`0x40000200`）为其他 owner 提供派生 RGB 表。每次渲染依据当前完整图层栈准备不可变owner表；已附着plane存在当前会话表时消费该表，否则重建归档profile；`PreviewScene` 为其快照持有这些表。源像素、helper payload、CEL 字节、历史和 dirty 状态仍由原有对象拥有；派生表没有归档字段。Canonical保存预览消费实时表，重开依据helper字节重建。编辑、Undo和Redo在消费者准备下一次渲染时生效。

直通道 `DocumentData` 合成器、单像素采样、普通 `PreviewScene` 源、原生图像输出、准入CEL打印图及 canonical CEL 预览均消费这些表。各路径原有的遍历、混合与精度合同分别保留。CLI `paintman_process input.cel output.png render` 使用 `render_retas_image_base`，`--png16` 选择 64 位目标。[原生图像输出合同](../native-image-output-contract.md)定义 typed 根终端。

## 表生成

Adjust plane（`0x40000010`）存储 big-endian kind；非零 kind 后跟有界 helper section。尾部字节保持 raw，渲染读取字段时不复制跳过的 suffix。

| Kind | 派生平面表 |
| --- | --- |
| `1` Contrast | R/G/B 共用一张 256 项 BYTE 表；先 contrast，再 brightness |
| `2` Level | 四张 BYTE 表；输出通道为 `master[channel[i]]` |
| `4` Tone Curve | 使用现有 spline 或 Bezier kernel 的四张 BYTE 表；输出通道为 `master[channel[i]]` |
| `0` | BYTE identity，不要求子 section |
| 未知非零 kind | 跳过一个有界 section，保留 BYTE identity |
| `0x8000` Dust | 读取有界标量 payload，保留 BYTE identity |

Contrast 和 brightness 分别在零值或超出 `[-127,127]` 时不产生变换；另一字段有效时仍执行。普通光栅滤镜编辑器保留自己的参数校验。

Level 以 high 为锚点计算线性公式，包括非零 low 端点；表项0直接使用 low 输出端点。它先将线性结果截断并夹紧为整数表，再乘存储的倒数、执行 gamma，最后再次截断/夹值；精确顺序见 [Level 合同](../filter-level-document-contract.md#channel-tables-and-arithmetic)。BYTE 输入 1、输入范围 0..2、输出范围 0..1、gamma 2 的结果为 0；相应 WORD 输入 257 映射为 2896。Tone Curve 保留原版端点采样，默认spline的master与通道组合把BYTE白色255映射为253。多点Spline按局部采样线段顺序写表，后写覆盖先写；多点Bezier在尾填前，保留1024个dyadic样本中每个舍入x的最后写入。[ToneCurve合同](../filter-tone-curve-document-contract.md#tables-and-numerical-sampling)定义算术与区分字面值。

这些 Adjust binder 始终生成 256 项 BYTE 表，包括 64 位 owner 和输出。Tone Curve接受2..10个有序点的载入Bezier记录；点编辑器保留最多产生四点的限制。完整WORD adapter的限制属于另一个builder。即使所有项均为 identity，表的存在也有独立语义。

## 已附着helper与命令

```cpp
enum class AdjustFilterExecution {Direct, AcceptedSettings};
DustFilterResult Document::execute_adjust_filter(const AdjustParameters&,
    AdjustFilterExecution, std::stop_token = {},
    const std::string& label = "Adjust filter");
bool Document::accept_adjust_settings(std::size_t layer, std::size_t plane,
    const AdjustParameters&, const std::string& label = "Adjust settings");
bool Document::bind_adjust_plane(std::size_t layer, std::size_t plane,
    std::stop_token = {});
```

`Plane::runtime_adjust_cache`持有不可变R/G/B BYTE表及精确helper字节witness。Plane和owner复制、结构历史及渲染快照保留这些表。直接替换helper字节使witness失效，转而按归档profile重建。Cache属于进程状态；新增指针改变C++ `Plane`布局，消费者需要重建。CEL/DGA schema保持不变。

`can_apply_document_filter`仅对Contrast、Level、ToneCurve准入Adjust owner，要求owner可见，且至少一个child同时marked、visible、operable。查询忽略owner标记、owner operability和current-child有效性。三者的普通`Document::apply_*_filter`包装分派到Adjust executor。Raster preview token保留独立的仅光栅合同。此headless路径不增加菜单或对话框行为。

Executor独立表示原版dispatcher的执行合同，与query分开。`Direct`以文档DPI绑定新child，追加时保留current child和旧marks，并发布typed AddPlane历史及child dirty latch。Undo分离同一child及其表；Redo追加并选中该child、清除其他marks；后续Undo删除当前尾部child时选前一child。原版dispatcher在binder返回false后会留下已释放helper，重建在发布前原子拒绝该完整操作。

`AcceptedSettings`接收八种参数helper之一已经校验并完成的参数packet。Gaussian和Dust的helper-only对话框成功完成返回1219，保留具有全新identity表的child，不增加addition history或dirty。其余六种返回1，丢弃临时child。公开Apply query仍拒绝Adjust上的Gaussian、Dust、Unsharp、HSV和ColorBalance；显式调用独立executor属于headless执行，不能作为菜单可达证据。此接口不为无参数或未知helper提供交互packet。调用者持有持久参数及Repeat选择，每次调用重新提供设置。Opaque suffix字节在调用返回前保持借用不可变。无界面命令在复制前核算参数包、校验副本、同级平面和历史记录的存储，检查累计字节数和八倍参数包访问量是否溢出。新child使用重建的通用Adjust名称，原版对话框标签属于UI范围。

对于既有child，`accept_adjust_settings`保留helper kind及归档suffix。Contrast/Level/ToneCurve确认返回1，重新生成表并记录仅含参数的历史；Undo/Redo使用回放参数和当前实时选区重建表。Gaussian/Dust确认返回1219，保留当前表与确认参数，不增加settings history。每次接受设置都置child dirty latch，包括序列化参数相等时；Save清除此latch。Unsharp/HSV/ColorBalance及无参数helper确认返回1并进入无效原生offscreen访问，重建原子拒绝。`set_adjust_parameters`保持独立payload editor语义，为全部八种helper提供参数历史；它保留既有live Gaussian/Dust表，不虚构绑定。

`bind_adjust_plane`显式使用文档当前`RegionSelection`调用已附着helper。选区变化及渲染只消费保留表，不重新绑定。Gaussian中，设owner原点为`O`、child Common DPI为`d`、owner DPI为`D`。Carrier矩形从零开始，尺寸使用`selection_carrier_size`；各边映射为`trunc((edge - O) * d / D)`。存储选区bbox仅平移为`bounds + selection.origin - O`，不缩放DPI。任何非零state与carrier交集为空时，返回false并保留精确原表，不读取mask位、Gaussian半径或carrier DPI。State0和非空交集进入无效offscreen布局，在修改前抛错，包括半径零。Dust在Adjust family门返回false，保留当前表。安全表型helper从全新BYTE identity重建，不依赖旧cache。

原版生命周期在`634C20`创建新表，`634F90`仅转移helper所有权，`634FF0`复制表而不重绑。已观察的helper替换caller没有向Gaussian提供已填充的表；正常新建Gaussian profile为identity。Binder测试可提供不同旧表以验证无写入合同，但不意味着原版存在该状态的producer。Batch adapter `6537E0`属于另一命令族BatchSet。

## Owner 作用域与组合

规划器从最后一个到第一个遍历完整保存 owner 栈，然后才由请求排除 selection、shadow、隐藏或 color-check 对象。启用的 Adjust owner 按保存正序组合启用的平面：

```text
平面累积：accumulator[i] = nextPlane[accumulator[i]]
owner 累积：active[i] = thisAdjust[previousActive[i]]
```

Adjust owner 的首个 signed big-endian specific 字段提供单次待恢复标志。非零标志保存进入时的活动映射；下一个非 Adjust owner 获得新映射，随后恢复所保存映射。隐藏或被请求排除的非 Adjust owner 同样消耗恢复。每个启用 Adjust 都覆盖待恢复标志，因此后续 global Adjust 会取消先前的单次恢复。禁用 Adjust 不改变活动表或待恢复标志。该状态机只有一个保存映射，不是作用域栈。Opacity、锁定和选择标志不控制表绑定。

原版全新 Adjust owner 在没有启用 child 时保留 mode-0 holder，可能进入不安全的表复制路径。重建为空或全隐藏 Adjust owner 指定确定性的 BYTE identity，这是现代安全策略。原版先绑定 BYTE child 再隐藏所有 child 的 owner，通过另一条依赖历史的生命周期保留 identity cache。

## 像素消费者

### General 与已 resolve 的 owner cache

同 DPI General RGBA plane 在各自终端调用前使用表。Line、Paint、Shape 和 Ruler 消费者在 owner cache resolve 后、与其他 owner 合成前使用表。对整篇文档的扁平图像做映射会改变图层顺序、alpha 和非线性结果。

两个目标精度下，General profile 都将 RGB 映射为统一 `Pixel` 通道：

```cpp
mapped.r = 257 * red[source.r >> 8];
mapped.g = 257 * green[source.g >> 8];
mapped.b = 257 * blue[source.b >> 8];
// Alpha 保留现有 typed density 转换。
```

WORD 源使用高字节，因此 identity 将 `0x0100` 映射为 `0x0101`。Staged materializer `5EBFA0` 使用 `word / 257` 索引，是独立 profile。普通一位、byte-mask、RGB24 的存在样本 leaf 和缩放 bitmap leaf 均忽略 RGB 表。没有 leaf 的源/目标组合仍按原生 default dispatch 跳过存在样本。

`PreviewScene`映射原始同DPI RGBA plane和已resolve的矢量cache。其普通RGBA源路径按`63E860`及typed handler跳过所有child/scene DPI非恒等比例，包括opaque plane；这些plane既不执行邻域重采样，也不做LUT映射。低位深转换adapter保留自身源颜色行为，转换后的RGB不作为原始RGBA源再做Adjust。平面mask视图保持alpha可视化，不准备或消费RGB表。普通scene源持有不可变映射，不受后续参数修改影响。

### CEL打印中间图

[CPU/QImage打印consumer](text-font-backend-contract.zh.md#纯text-cel打印图像)在绘图前对完整saved栈规划表，与打印的owner可见性覆盖独立。Adjust自身+A8是空draw槽（61B270，PE ret12），但63C4A0仍读普通owner预绑定的+F0/F4/F8；清draw packet不清这些表。General逐plane查表，同DPI普通Line/Temp在cache resolve后单次查表，再进入typed打印终端；Text及present mask/scaled/RGB24 leaf忽略表。General opaque缺块使用mapped-white RectFill；私有Line/Temp cache模拟完整加载首刷，每逻辑块均持有透明白backing和padding，故owner2带表即使无墨也走present-sample算术。Null cache仍跳过，原版后续partial-refresh历史仍在范围外。Paint/Select32/64同DPI另接六种LC/Face child及有界AA2材质cache，单次外层浓度/XY、隐藏完整准入和null跳过；全部mode在resolved cache单次查表，fresh-load每逻辑块透明白backing使opaque带表走present终端，原版动态刷新历史独立；Ruler32同DPI另接normal2缓存，按物理块重置Common材质、正序LC/circle继承，Line companion仅所有权/借用，fresh白A0块和单次外层owner/Adjust终端；Shape32同DPI另接normal2缓存，正序command按Line→Region首Face分别flush，companion仅所有权而不独立绘制，fresh白A0块后单次外层owner/Adjust终端；隐藏完整准入、延迟材质准备与累计storage/work共享前序owner账本；Frame Origin/Camera另接独立正序CPU/QImage后置pass，保留自身owner/child可见性、preference高byte颜色、opaque outline与shift8 alpha64 helper；content alpha保留到Frame及白纸finish，最终尺寸Qt输出保持Frame 1px，无Frame缩放保留原opaque像素；plan/遍历/adapter buffer共用账本；有界NotPrint、cache AA/深度/DPI准入、安全identity/unsafe helper边界和独立raw白纸finish见链接合同。Planner与打印target/source/cache共享账本，不修改源或附着表。

### LightTable Ruler源

显式Qt[灯箱profile](light-table-render-contract.zh.md#ruler参考缓存)在typed normal/copy终端前对认证Ruler32 normal2 cache查表一次。Ruler不计root count但消费全局copy，因此复制fresh白A0时保留mapped latent RGB，inverse表可得黑A0。整篇source straight及后置row/set浓度仍独立；General/Text表规则不变，planner与Ruler source共享账本和取消，旧None/model/UI默认不改。

同一[有界Shape source](light-table-render-contract.zh.md#shape参考缓存)亦在normal/copy前对resolved cache单次查表，copy含latent A0 RGB。Shape即使无command或null cache也计root count；整篇source单独决定straight，再后置row浓度。Line/首Face cache、Texture快照及table规划共用累计资源和取消。

[有界Temp参考源](light-table-render-contract.zh.md#temp参考源重绘)在typed终端前对document-sized normal1重绘查表一次；owner XY属于几何，无第二次外层transfer。缺carrier安全拒绝；完整隐藏准入、累计计费、root copy、source straight及后置row浓度顺序独立。 普通Line/Vert-Line沿同[normal1参考重绘](light-table-render-contract.zh.md#普通line参考源重绘)，四Pure/Vert alias及LC材料区别于ordinary Common/Raster8 cache。

[Paint/Select normal1参考源](light-table-render-contract.zh.md#paint与select参考源重绘)亦只在typed copy/normal前对完整target temporary查表一次。LC及全部Face材料先直接合成，root计数、整篇straight及row浓度仍独立；完整隐藏图、deferred材料和source/table计费共享取消及累计准入。

[显式参考quality](light-table-render-contract.zh.md#显式直接矢量质量)在同单次cache查表前选择Normal1/AA2直接重绘。AA2可改变Adjust前的同child样本/alpha，但table规划、root copy、source finish及row/set浓度顺序不变。两quality的Paint材料均deferred，ordinary AA2 print consumer独立；PreviewOptions新字段要求C++ consumer重编。

[矢量参考owner终端](light-table-render-contract.zh.md#矢量参考owner浓度与mode)在这次cache查表后准入effective density0..100/modes1..5。Owner2强制100并走opaque present-sample，局部忽略copy；其余mode1/3/4/5因fresh child-mode1走normal。全局root-copy/straight独立，包括小Ruler2与Text混合；density0仍完整准入/渲染，后置row浓度独立。

[直接owner64 source](light-table-render-contract.zh.md#depth64直接参考owner)沿actual target32 Line/Face重绘及同单次resolved-cache查表。Saved owner64不选择WORD cache transfer，不改变root copy/straight或后置row；Ruler/Shape沿下文独立actual-depth cache transfer；Direct-owner mixed DPI沿所链接几何/材料证书。

[既有WORD参考cache](light-table-render-contract.zh.md#depth64既有参考缓存)亦准入Ruler/Shape64，保留WORD材料/flush/resolve，RGB单次查表后64DE10缩到32并换算alpha。Inverse表下fresh白/A0 copy为black/A0，opaque present为black/A255；八字节backing共享前序成本，null完整准入后跳过，root copy/straight及后置row浓度独立。

[平移Paint/Select source](light-table-render-contract.zh.md#平移paint与select的材料查询)先resolve正确的global gradient/affine Texture query，再执行单次Adjust。Owner XY在查表前参与几何和原版材料坐标，scalar/root finish及后置row独立；stored Ruler/Shape cache仍使用local材料相位。

[Ruler/Shape WORD打印profile](text-font-backend-contract.zh.md#cel-ruler与shape的word打印缓存)在64DE10缩窄及alpha换算前仅对actual64 cache RGB查表一次。蓝/A32768/owner50经inverse后纸色 `(255,255,192)`；opaque fresh白/A0经present leaf得black。八字节准备共享账本，内容alpha保留至Frame，独立于LightTable root finish。

### 导出文档的暂存路径

[`prepare_raster_export`](raster-export-contract.zh.md)先从完整保存源栈规划表，再构建全新depth32文档。`5EC960`先对普通光栅执行ChangeResolution2，再应用BYTE表、固定RGB和owner浓度；因此mode5对白键的判定使用映射后颜色。公开caller传入AlphaCopy=false。`5ED450`先resolve矢量/Shape/Ruler采样再映射；TraceType0使用weighted4x，其他类型使用modal4x。Bitmap-line分支忽略Adjust表。类别过滤、裁剪与尺寸选项、输出sink、分组浓度和CLI发布见导出合同。

### Typed RGBA 终端

Normal copy 即使在源 alpha 为零时也写入映射后的隐藏 RGB。普通合成保留源 alpha 与目标全不透明判定。固定平面 RGB 不替换 RGBA 光栅 RGB；现有 WORD fixed-alpha 与 density 的按位 OR 继续有效。

原生 Line 请求预先物化完整文档临时面，包括没有几何的图块。存在表时，copy 因此在整个逻辑请求内映射透明白色，包括完全空的 Line owner。重建遍历该区域并保留发生变化的隐藏 RGB；未改变的透明白色继续使用稀疏分配策略。

存在表时，mode-5 非 copy 在映射前按原始源位深检查精确白色；copy 绕过该白键。不对映射后白色再次判白；WORD 近白经高字节转换变为白色后仍参与合成。没有表时，保留现有转换后白键。

Opaque 存在样本先映射 RGB，再使用现有 selector-1 算术，包括 WORD 目标上的数值 alpha 255。Opaque 缺块先通过项 255 映射白色，再执行 RectFill 算术。设目标最大值为 `M`、位数为 `bits`、目标 alpha 为 `Ad`、映射后白色为 `Cw`：

```cpp
if (Ad == 0) Cd = M;
Cd = max(0, Cd - (((M - Cw) * (M - Ad)) >> bits));
Ad = M;
```

乘法使用宽整数。除数为 256 或 65536；普通存在样本合成除以 255 或 65535。因此空目标上，映射后白色 0 产生颜色 1。Adjust owner 自身不进入原生 fast-copy owner 计数；表的存在不关闭 copy。

## 限制与证据边界

归档重建以`invalid_argument`拒绝活动helper `8, 0x10, 0x20, 0x40, 0x80, 0x100, 0x200, 0x1000, 0x2000, 0x4000`，源字节和参数编辑器仍可用。`634C20`在plane偏移A0/B4/C8初始化三条BYTE表记录。这些binder中的多数把`[plane+A0]`当作offscreen指针读取，但该值实际是首条`RCPointer`记录的vptr。它所读取的所谓depth是vtable中的函数地址，后续scratch分配与未检查的使用没有有效图像合同，不能把普通滤镜算法替代到这条归档路径。Dust的family判定返回false且不写表，loader忽略返回值，属于另一种明确行为。非活动helper只保留有界包装，不执行binder。

Gaussian在所谓offscreen访问前读取owner document与实时选区。标准CEL加载先调用owner archive方法，再附到document，因此归档路径解引用空document。保存的live Gaussian helper重开后保留字节、没有runtime表，活动渲染拒绝不安全归档profile。保存预览仍可显示保存时有效实时表的结果。附着绑定遵循上文选区及cache规则。

规划器检查图层和平面数量、可寻址存储和累计工作量是否溢出。在相应分配或生成前计入完整栈、wire 访问、持有表、组合与有界曲线工作。原生输出与光栅源和矢量 cache 共用这些预算。`length_error`、畸形包装、无效数值参数和取消均不发布部分渲染。`has_unrendered_content()` 报告无效活动 profile；CLI 失败保留原输出文件。

静态目标为PaintMan6.6.0.0和rcwCmn6.5.8.0。核心公式和作用域依据`43FE40`、`61B350`、`614C00`、`614CF0`，plane初始化/加载`634C20/634CF0`，BYTE binder `65DE60/664A40/66A6F0`，General遍历`62AEF0/63E860/63C4A0`，RGBA leaf `64C630/64DE10/64F020/64FB40`，以及runtime `RectFill64`和`RenderPixelColor64Alpha`。PaintMan108874–108892确认先archive后attach，898573–898585初始化空owner document，1001744–1001886确认Gaussian的document访问和live选区早退。命令生命周期依据还包括`6552E0/655510`（query/execution）、`634DD0`（settings）、`449DF0/449E80/449F20`（参数历史）、`44AF60`（addition replay）、`6E00E0/6E2CE0`（Gaussian/Dust完成）及`659080/65C3A0`（Gaussian析构）。原版plane-stack分析定位owner remap生命周期。x87指令流、原版runtime像素golden、其他版本与平台执行分别保留证据边界。

同文档 General 浮动捕获通过 `672050` 新建 payload owner，再通过 `60D840` 复制共同字段，不继承 owner RGB 表。其 flatten 和最终新建 helper 都保持无映射，普通文档 remainder 则消费自身映射。通用外部 runtime clone 可通过 `61FBB0` 复制源持有的表；这些表属于传入 runtime payload，不属于当前文档 Adjust 栈。重建归档剪贴板 payload 不包含这些 runtime 表。

Viewport affine采样仍属于UI消费者。普通RGBA显示使用上述selector跳过规则，导出重采样使用暂存策略。UI/UX、鼠标、Windows和实体笔执行不在这些headless检查范围。Runtime cache改变C++ Plane布局，CEL/DGA schema保持不变。光栅导出及附着helper命令提供独立C++ API。

## 行为检查

`tests/adjust_render_contracts.cpp` 覆盖独立数值字面量、作用域覆盖/恢复、隐藏与排除 owner、正序平面组合、安全 identity profile、不安全活动 helper 拒绝、资源拒绝、取消、typed 终端、普通预览快照、mask 隔离、Line resolve、实际CEL保存重开、安全Adjust Apply query与typed addition回放、已完成设置的1/1219结果、实时Gaussian几何与表保留、cache witness失效及仅参数settings历史。`tests/adjust_render_cli_contracts.cpp` 运行真实 headless 可执行文件，以独立指定像素比较完整 PNG8/PNG16 输出，包括零 alpha 隐藏 RGB 和失败发布行为。

```sh
cmake --build build/macos-arm64 --target paintman_adjust_render_contracts paintman_adjust_render_cli_contracts paintman_process -j 4
ctest --test-dir build/macos-arm64 -R '^paintman_adjust_render(_cli)?_contracts$' --output-on-failure --timeout 60
```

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
