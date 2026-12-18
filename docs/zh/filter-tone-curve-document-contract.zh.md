# ToneCurve 文档驱动合同

本文是[英文权威合同](../filter-tone-curve-document-contract.md)的阅读译本。

## 接口与所有权

```cpp
FilterDriverResult Document::apply_tone_curve_filter(const ToneCurveSettings&,
    std::stop_token = {}, const std::string& label = "Tone curve");
FilterPreview Document::capture_filter_preview(FilterKind, std::stop_token = {}) const;
FilterDriverResult FilterPreview::run(const FilterSettings&, bool cached_preview = true,
    std::stop_token = {});
FilterDriverResult Document::commit_filter_preview(FilterPreview&,
    std::stop_token = {}, const std::string& label = "Filter");
```

普通 ToneCurve 使用[共享 Document 准备与 typed history 协议](../filter-gaussian-document-contract.md)。Preview 持有深复制 baseline 与不可变选区，绑定原 Document，副本共享单次 token。调用方串行访问，join worker 后接受，并保持 Document 存活。每次 run 从 baseline 开始；成功接受消费全部别名。

公开 profile 接受 interpolation0二次 B-spline 或1 Bezier，四组 record 依次为 master/red/green/blue。Spline每组接受2..32点；BYTE Bezier接受2..10点，包括外部载入的5..10点记录。原版点编辑器最多产生四个Bezier点。点坐标在0..255内，x严格递增。普通Document在所有目标深度都使用BYTE表；独立完整WORD Bezier builder接受2..4点，因为原版调用方的临时缓冲更小。Document 入口和 preview run 都在首次分配参数副本前，将四组记录完整复制到固定 stack 存储。分配回调可改变调用方 vectors，但不会改变已捕获请求。

命令 query 接受可见 owner，family 为 `10000100`、`10000400`、`11000800`、`11001000` 或 `18004000`，current child有效，且有 marked、可见、可操作的 child。Raster 执行接受其中排除 `10000400` 的四种；该 family 的 Apply/repeat 不执行 ToneCurve，Setup 从 ownerless 纯参数对话框保留接受的参数。Chart 和 Adjust 保持独立消费者。

Owner 执行要求 marked、可见且可操作。可见的 active mode4 child 单独执行，不受自身 mark 或 operability 限制。其他模式按存储顺序处理 marked visible child。Canonical24/32/64位存储执行；1/2/8/16位 child 返回正常 worker false。Common 宽高/深度匹配 raster 存储；owner、child Common、raster 和 carrier DPI 可不同。

## 表与数值采样

每种目标深度都构造四张新的256项 BYTE 表。各最终通道表为 `master[channel[input]]`。[普通物理表型 worker](../filter-contrast-document-contract.md#byte-tables-and-physical-storage) 提供入口00分配、稀疏块处理、alpha门控及RGB24第四字节写入。64位映射各 RGB 高 BYTE，写入 `mapped << 8`，RGB门控检查完整 alpha WORD。Mode4用组合 red 表映射 alpha高BYTE，清零低byte并保留RGB。Mode5使用普通alpha门控。

### Spline

Builder在控制点跨度内采样256项。两点记录先计算斜率，再算 `slope*(x-firstX)+firstY`，加0.5后截断。x从firstX开始，每次增加 `span/256`，因此排除最后控制端点。默认单表将255映射为254；master/channel组合将255映射为253。控制点 `(0,0),(3,104)` 在保留binary64求值顺序时将BYTE索引144映射为58。

三点及以上时，每个控制段细分32次，端点使用外推控制点。二次采样使用 `(c*p2+b*p1)+a*p0`，其中 `a=(1-t)^2/2`、`b=t-t*t+0.5`、`c=t*t/2`。每对相邻样点建立自己的局部网格：

```text
step = control_span / 256
x = min(previous.x,current.x) + offset
index = trunc0((x-firstSampleX) * binary64(1/step) + 0.5)
offset = 0, step, ... while offset <= abs(current.x-previous.x)
```

每次访问先求斜率，再乘法线性插值y，加0.5并截断写表。同一索引以后写覆盖先写。零距离样段也用previous.y写一次。控制点 `(0,0),(128,128),(255,255)` 的单表索引129→129、255→254；`(0,0),(64,255),(255,255)` 的索引10映射为34。

舍入后的局部网格可能留下未写入表项。对 `(0,0),(1,1),(14,14),(49,49)`，binary64模型跳过BYTE索引128：相邻归一化值127.49999999999999与128.5分别舍入为127与129。原版分配整数scratch时不初始化，因此该项没有静态确定的原版值。重建在BYTE和WORD表域都将未写入项初始化为零；普通Document与Adjust消费者共享该确定性内存策略。实际写入项仍保留已恢复的写入和覆盖顺序。

### Bezier

两点使用 RT舍入的直线及常量前缀/尾部填充。三至十点使用1024次采样，`t=i/1024`、`i=0..1023`。De Casteljau 每级计算 `(1-t)*p+t*q`，再调用既有 `rtDouble2Short` 转换。舍入后的x受前一次样本和端点x约束。相同x保留最后一次样本；最终端点开始常量尾部填充。采样后直接执行该填充。

`(0,0),(64,255),(128,0)` 的最终表项32为97：样本260覆盖该x的前序样本。`(0,0),(85,255),(170,0),(255,255)` 的表项64为112。两点Bezier identity保留255，因此普通64位白色写为 `0xff00`，低byte不保留。

五点记录 `(12,18),(48,220),(106,35),(190,238),(244,61)` 的BYTE表项12/96/128为20/130/135；表项0..11为18，244..255为61。十点记录 `(7,230),(24,15),(43,210),(67,40),(93,190),(121,20),(151,225),(180,55),(216,205),(249,12)` 的表项7/96/248为224/117/15；0..6为230，249..255为12。默认Bezier master是identity，因此这些值也是最终通道表值。两组记录的尾填都会覆盖最后一次端点样本。

Raster/DocumentData adapter在64位保留完整WORD表域：Spline控制坐标乘256，Bezier控制坐标乘257。其中三/四点WORD Bezier使用65,536次采样，`t=i/65536`、`i=0..65535`。Evaluator将舍入x/y的低16位符号扩展；caller用前次和端点坐标约束x，再存储y的低16位。此完整WORD profile在发布前拒绝五点及以上。Adjust渲染使用BYTE表，即使输出64位也接受最多十点的载入记录，并保留独立的 `mapped*257` writer。

## 选区、history 与限制

ToneCurve共享 [Contrast选区谓词与正常结果策略](../filter-contrast-document-contract.md#selection-and-history)。State0/1扫描实际目标页。State2–4先将未缩放的stored bbox加上selection-to-owner平移，再与该页相交。每个像素随后用逆向Common-DPI坐标 `q=trunc0(pixel*ownerDPI/childDPI)` 检查该矩形；state3/4还在 `q-translation` 读取原carrier位。Raster与carrier DPI不增加该谓词的比例。早期矩形为空时返回正常false。

正常false恢复失败child的完整源，包括物理padding和缺块。前序已完成写入与普通prebinding dirty保留。正常1/2保留Redo，不新增history；1219即使identity或item为空也记录typed ROI history。普通history使用child0映射的公共窗口。Cached preparation不预绑定；接受使用各raster child自己的窗口，并为每个ready正常结果记录1219。关闭预览保留普通状态/history策略。回放影响绑定ROI，保留native dirty；Save清除这些dirty。

参数副本、capture、曲线工作、兄弟扫描、COW、新backing及typed history共同核算存储和工作量。无效参数/存储、坐标溢出、分配拒绝、取消及过期接受时，完整live文档与history保持不变。实际准入RGB24物理末尾第四字节访问时，在解引用前拒绝完整候选。这些是现代安全/资源策略。Native registry/preset读取器保留超出编辑器上限的Bezier计数。通用BYTE evaluator的行距为十个点；11点及以上使行重叠并越出栈矩阵。独立WORD caller只将缩放控制点复制到四个栈POINT；第五点已覆盖保存的栈帧。重建拒绝BYTE超过10点及完整WORD超过4点的输入，并保留完整输入和history。

## 证据

静态目标为PaintMan6.6.0.0 x86与rcwCmn6.5.8.0。PaintMan 第1026066–1026114行定义新的BYTE holder与master/channel组合（`66A6F0 -> 66A1A0(...,0)`），第1026134–1026155行定义共享备份/worker/恢复；Spline采样 `605EA0` 位于855841–856193行，Bezier `668B10` 位于1023561–1023721行，使用 `6688C0` 求值。两种插值分支各自为普通执行选择BYTE存储。公开加点路径1028020–1028059、1028298–1028307将Spline限制为32点、Bezier限制为4点；插值改变时在1023805–1023842将四组记录重置为两个端点。Registry与preset读取器在1025820–1025863、1024661–1024696保留原始计数。BYTE evaluator矩阵位于1023124–1023324；四POINT的WORD复制位于1023357–1023394。

`tests/filter_tone_curve_document_contracts.cpp` 覆盖独立Spline/Bezier字面值、WORD上的BYTE写入、共享adapter算术、未写入项的确定性策略、32点Spline记录、载入5/10点Bezier字面值及完整WORD拒绝、物理RGB24副作用、稀疏backing、正常失败、mixed DPI、cached/普通history、动态参数冻结、分配拒绝、过期token、取消和累计限额。Adjust测试独立消费修正后的表。MainWindow将普通direct/setup/repeat接受路由到Document API；采样视觉预览保留Raster adapter。原版执行、x87环境一致性、其他版本、视觉parity、Windows与实体输入不在这些证据范围内。
