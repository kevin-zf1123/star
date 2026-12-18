# 滤镜选区合同

本文是[英文权威合同](../filter-selection-contract.md)的阅读译本。公共光栅 FILTER 命令在预览、执行与重复执行时消费当前选区。13 个 RGBA 后端 kind 共用输出选区语义，Dust 另有分量处理顺序。RGB24 表型滤镜按当前物理样本门控，并保留其[core 合同](../filter-rgb24-contract.md)描述的副作用。设置与重复执行状态保存滤镜参数；选区由每次执行独立捕获。

## 1. 接口与所有权

```cpp
FilterResult apply_filter_region(Raster&, FilterKind, const FilterSettings&,
    Rect target_bounds, const FilterExecutionOptions& = {},
    std::stop_token = {}, const std::optional<RasterSelection>& = {});
FilterResult apply_filter_region(DocumentData&, FilterKind,
    const FilterSettings&, const std::optional<Rect>& document_bounds,
    std::stop_token = {}, const std::optional<RasterSelection>& = {});
```

Raster 入口的 bounds 与 coverage 都使用目标局部坐标。`DocumentData` 入口用 owner layer 原点平移文档 bounds；coverage 已处于 owner 局部坐标。子 plane Common 原点为元数据，不增加平移。原有 `apply_filter` 重载保留整幅执行。新入口增加 C++ 符号，不改变现有类型布局、签名或 CEL/PFF 存储。

`DocumentData` 执行在发布前准备所有合格目标。任一目标取消或拒绝，整个输入文档保持不变，包括已处理的较早目标。Gaussian 保留当前 plane 策略；其他 kind 保留原有 layer 与兄弟 plane 策略。

无缓存的普通 `Document::apply_dust_filter` 读取 live `RegionSelection`，拥有独立的 [Dust driver 与 typed ROI history](../filter-dust-contract.md#ordinary-document-driver-and-history)。Child0公共窗口非空时，它先绑定全部子项，再执行 marked 目标。正常 `Skipped` 和 `WorkerFailed` 保留 prebinding dirtiness 及已完成 worker 的写入，不新增 history；取消和拒绝保留完整 live 输入。因此，空 worker bounds 可以与 dirty binding 共存。成功 worker 即使没有像素或 backing 变化，也记录一个 typed item。

[普通 Gaussian Document driver](../filter-gaussian-document-contract.md) 使用相同的 marked 遍历和 typed 发布协议，但有自己的 carrier-page 几何、未缩放选区 bbox 和普通平移 mask 采样。其 `DocumentData` current-plane adapter 保持独立接口。Gaussian Document 即使 mask 全零也物化完整最终复制范围；state0 的 work 本身为空或处于目标之外时，仍可复制相交 margin。

普通 [Contrast](../filter-contrast-document-contract.md)、[Level](../filter-level-document-contract.md) 和 [ToneCurve](../filter-tone-curve-document-contract.md) Document driver 共享 BYTE 物理写入、逆向 Common-DPI 逐像素选区门控及 typed history。Bitmap 门控在逆向映射坐标减去 selection-to-owner 平移后采样原 carrier。State0/1扫描实际页；state2–4早期矩形为空时返回正常 worker false。其 Raster/DocumentData adapter 保持独立。

表型滤镜的`Document::apply_*_filter`包装也通过专用[附着helper executor](adjust-render-contract.zh.md#已附着helper与命令)支持Adjust owner。Adjust query、结构追加历史和保留会话表，与raster preview token及ROI history分开。

[普通AutoContrast文档驱动](../filter-auto-contrast-document-contract.md)在完整源统计后使用相同逆向Common-DPI谓词；64位消费完整WORD表。低深或最终矩形为空的正常false在统计后恢复当前child；非空矩形上的全零mask仍成功。

普通[HSV、ColorBalance和Unsharp文档驱动](../filter-color-document-contract.md)使用逆向Common-DPI选区、marked遍历、正常false恢复及typed普通/cached history，数值内核和backing规则按位深保留。[四种固定卷积文档驱动](../filter-convolution-document-contract.md)先从完整源计算，再执行逆向映射的输出门控；mode4滤alpha并保留中心RGB。全部13种共用baseline token与接受协议。

## 2. 选区与源采样

下表描述 Raster/DocumentData region adapter。全部13种普通Document driver使用各自的几何及正常结果发布合同。

|输入|执行|
|---|---|
|状态 0 或 1|LUT、颜色与固定 kernel 滤镜处理完整合格目标；Gaussian 保留单独裁剪到文档页的工作矩形。Dust 在状态 0 使用真实选区 carrier 矩形及保留原点，在状态 1 使用存储的逻辑矩形。|
|状态 2|平移并裁剪逻辑矩形，忽略 mask backing。|
|状态 3 或 4|逻辑矩形与实际不可变 mask coverage 相交；RGBA 的洞与未选外角保持不变。|
|空矩形或空 mask|RGB24 固定卷积即使 bounds 裁剪后为空或 mask 全零，也会物化缺失左上 tile。其他 kind 在 bounds 裁剪后为空时保留内容、dirty 和 Redo。Bounds 非空时，AutoContrast 统计、HSV、ColorBalance、Unsharp、低位深 Gaussian、Dust 与 RGB24 表型 mode 4 即使 mask 为空也可分配缺块；其他 RGBA kind 保留 backing。 非空 bounds 的 Dust 扫描正常完成时，即使 backing 和像素都不变，也返回 `Applied`。 |

32/64 位 Contrast、ToneCurve、Level、HSV 与 ColorBalance 限制最终写入。四种固定卷积保留完整源邻域，包括选区外样本。[Unsharp](../filter-unsharp-contract.md) 在 32 位使用完整 BYTE 邻域；canonical 64 位邻域 getter 返回零，因此均值为中心 WORD 除以完整裁剪邻域的点数。[AutoContrast](../filter-auto-contrast-contract.md) 保留原版转置直方图遍历、typed 越界 getter，以及物化缺块并写入 observed 表项的完整普通行扫描；选区只门控最终应用。Gaussian 在 RGBA 深度保留现有完整邻域与选区 copyback。其[低位深最终复制](../filter-gaussian-low-contract.md)保留内容，backing 分配独立于实际 mask 位。RGB24 mode 4 可改变所选样本外的下一物理 B 字节或 padding。

[固定卷积低位深路径](../filter-convolution-low-contract.md) 绕过卷积：1/2/8/16 位目标返回 `Unchanged`；RGB24 保留已有字节，仅将缺失左上 tile 分配为白色。其选中样本的四字节 identity copyback 没有 mode 4/5 分支，允许访问物理末尾未拥有字节时原子拒绝。

[HSV](../filter-hsv-contract.md) 在 24/32/64 位转换存储 RGB，没有 alpha 或 mode 4/5 门控，并保留 alpha/第四字节复制。非空 bounds 即使 mask coverage 全零，也会物化缺失左上 tile。其算术保留原版 BYTE/WORD 运算顺序，包括全零参数下的 RGB 变化。

[ColorBalance](../filter-color-balance-contract.md) 在 24/32/64 位以倒数乘法和 gamma 幂转换存储 RGB，独立于 alpha 和 mode 4/5。非空 bounds 物化 typed 左上 backing，保留 alpha/第四字节 identity，并拒绝实际消费的 RGB24 物理末尾访问。中性设置可以让 RGB 差一；低 packed/gray 深度保留原版拒绝。

[Unsharp](../filter-unsharp-contract.md) 接受全部七种 canonical 深度。Bounds 非空时在 mask 位判断前物化 typed 左上 backing。RGBA 以下保留已有字节；RGBA 还物化选中输出块。仅作为 halo 的缺块在 copyback 后保持缺失。存储 RGB 转换独立于 alpha 和 mode 4/5，两种 RGBA 深度都使用原始 0..255 阈值。

[普通 Dust](../filter-dust-contract.md) 在大小及工作矩形严格内含检查前保留有序扫描线发现、报告矩形 mask 导出与 visited 顺序。分量被拒绝时，物理源探测仍可分配块。随后 actual coverage 清除物理 carrier 内的分量点，优化全零分量块，再选择邻色。邻居读取及 seed 游标恢复也能分配原图块。被排除的分量点可以成为替换色邻点；先独立算完 Dust 再裁输出会改变该行为。

32/64 位普通 region adapter（Gaussian、Dust、AutoContrast、HSV、ColorBalance、Unsharp 除外）先计算不可变的完整源结果，再把选中像素的差异合并到私有候选。`changed_pixels` 仅统计这些差异，未选中的物理 tile backing 保持不变。代价是增加一个临时 raster 结果，以及对源和结果已分配 tile 并集的一次遍历。Gaussian、Dust、AutoContrast、HSV、ColorBalance、Unsharp、RGB24 表型滤镜与低位深固定卷积使用专用 region kernel 及各自的 backing 策略。

## 3. 命令发布

MainWindow 为 direct、setup 与 repeat 捕获 bounds 和实际 mask coverage。Repeat 把记住的滤镜参数与实时选区结合。FilterDialog 按相同半开区间与 mask 生成采样预览，worker 接收完整分辨率捕获。预览调用 Raster 入口，避免用合成 primary layer 替换已准入的 secondary-layer 模式。

Modal 结果仅在内容 generation、目标索引、选区值和选区 generation 仍匹配捕获时发布。通用 `Applied` 结果记录一条 `PreserveCurrent` history 并刷新共享视图；`Unchanged` 保留历史。非交互 Dust repeat 入口使用 `Document::apply_dust_filter`，包括独立的 query/execution 门控和公共 binding ROI。仅其 `Applied` 结果更新 repeat 状态并刷新文档视图。交互 Dust 使用 opaque baseline token 和实际选区 carrier。开启预览时，准备阶段不建立 binding；cached 接受即使遇到正常 driver1/2也记录逐子项 typed ROI history。关闭预览时，准备阶段保留无缓存 driver 和公共 binding 窗口。两条路径都通过 Document 发布私有 raster 候选；采样视觉预览保持独立。Chart 滤镜独立于 raster 选区。

Gaussian 交互接受使用相同的通用 `FilterPreview` token 及 cached/uncached 策略；repeat 使用 `Document::apply_gaussian_filter`。五 family 命令 query 与四 family raster 执行准入保持独立，因此 `10000400` 打开纯参数交互，repeat 不执行 Gaussian。Gaussian Common 与 raster DPI 可不同：worker 几何使用 Common DPI，半径使用 raster DPI，carrier mask 像素保持原比例。Contrast、Level 和 ToneCurve 也将 direct/setup/repeat 路由到 `FilterPreview` 及各自的 Document 入口。其 worker 使用逆向 Common-DPI 映射，独立于 raster 和 carrier DPI。纯参数交互与 raster 执行保持独立。AutoContrast direct/repeat使用独立Document入口，没有Setup，query拒绝current mode4；marked mode4 sibling仍执行。HSV、ColorBalance、Unsharp和四种固定预设的Apply/repeat及交互接受使用各自Document驱动；采样视觉预览保留上文Raster adapter。

## 4. 边界与证据

Region 入口支持现有 canonical 可编辑 32/64 位 raster；core Contrast、Level 与 ToneCurve 还按[物理字节合同](../filter-rgb24-contract.md)支持 canonical RGB24；AutoContrast 另有[typed 统计合同](../filter-auto-contrast-contract.md)。四种固定预设还接受[canonical 低位深 profile](../filter-convolution-low-contract.md)，[HSV](../filter-hsv-contract.md) 和 [ColorBalance](../filter-color-balance-contract.md) 接受 RGB24，[Unsharp](../filter-unsharp-contract.md) 接受全部七种 canonical 深度，普通 [Gaussian](../filter-gaussian-low-contract.md) 按独立 backing 范围接受低位深 identity copyback，[Dust](../filter-dust-contract.md) 接受七种 canonical 深度并保留有序发现及 typed 存储副作用。带选区的 `DocumentData` adapter 要求每个实际消费目标的文档、owner、plane Common 与 raster DPI 相同。不同 DPI 的兄弟目标使该完整候选原子拒绝。Dust Document 操作允许 owner/child/carrier DPI 不同，并独立映射各 worker。无缓存 history 使用 child0 公共窗口；cached history 使用各子项自己的窗口，并跳过空 binding。Dust 子项要求 Common/offscreen 元数据和 DPI 相符。除Dust以外的全部十二种Document滤镜在宽高/深度相符的前提下，接受各自正且有限的Common与raster DPI。采样/live 视觉预览、其他原生 profile、[Adjust 渲染](../adjust-render-contract.md)及原版像素与平台验收为独立能力。

原版对象是保存的 Windows PaintMan 6.6.0 数据库及其导出 ASM。静态路径如下：

|族|静态选区证据|
|---|---|
|LUT 与 AutoContrast 写入|`654220`，状态门 `654358–654366`，映射 mask/写入门 `6546FE–654781`、`654AB8–654B3E`|
|AutoContrast 统计|完整源直方图 `65E740`/`65ECA0`，字节扫描 `65E838–65E8A4`|
|固定卷积 copyback|`6579F0 -> 656980`，状态 `656AE7–656AFB`，映射输出门 `656D7C–656E1D`、`657182–657226`|
|HSV 与 ColorBalance|`663810`、`66392D–66393B`；`65C9A0`、`65CAB7–65CAC5`，随后执行映射 mask/写入门|
|Unsharp|`655E90`，状态 `655F63–655F77`，输出门 `656235–6562B3`、`6565B5–656633`|
|Gaussian|`65C0A0 -> 65BF90`，状态 `65C100`，bounds `65C253`，mask 分支 `65C2D6–65C2E2`|
|Dust|`6618A0 -> 6614D0 -> 660F00`；分量/ROI 为 `65FF20`，先 mask 后邻色为 `660B70`|
|无缓存 Dust driver 与 history|Query `6552E0`、marked driver `651960`、事务 `6540D0 -> 449720 -> 44C4E0`|
|Cached Dust 接受|Baseline `6577A0`、预览 `653250 -> 657920`（reset）再调用 `651960`；接受 `657700 -> 6540D0 -> 449570 -> 44C4E0`|

行为 suite 覆盖 13 kind 的 32/64 位矩形与带洞 mask、完整源响应、直方图及 halo 夹具、Dust 顺序、平移原点、多 plane 原子拒绝、取消及 no-op 的精确 backing 保持。Dust Document suite 覆盖 native query/driver 门控、公共与逐 worker ROI、mixed DPI、正常失败发布、空 history、native dirty latch、身份回放及异常原子拒绝。生产命令检查覆盖 direct、实时选区 repeat、预览、worker accept、modal stale 选区、history 和 secondary-layer Dust。检查以程序调用 QAction 和 dialog 控件，不发送鼠标或数位板事件。

```sh
cmake --build build/macos-arm64 --target PaintMan paintman_filter_selection_contracts paintman_filter_selection_ui_contracts paintman_filter_contracts paintman_filter_tool_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(filter_selection|filter_selection_ui|filter|filter_tool)_contracts$'
```

这些证据属于静态恢复和重建程序行为检查。原版 runtime 像素、6.6.8 行为、x87 位级一致、实体输入及 Windows 执行未验证。
