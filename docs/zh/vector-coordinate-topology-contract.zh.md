# 矢量坐标与原生 Face 拓扑

本文是[英文权威合同](../vector-coordinate-topology-contract.md)的中文镜像，区分生产 Face 消费者与可选几何证书 API，并定义仿射块与源复制变换、选区遮罩 DPI、手势 carrier、普通显示终端及直接图像 context。CEL 持久记录仍是几何来源；派生 raster 与准入决策不改写原记录。

## Face 投影与渲染

私有 `vector_archive_detail::project_native_paint_faces` 为 Document 合成及工具输出准入准备 Paint/Select Face。混合 Line/Face、Shape、剪贴板 Shape 借用和 batch Region 投影使用相同的结构降低。公开 `project_vector_paint_plane` 与 `project_vector_paint_planes` 保留[轮廓认证](../vector-paint-contract.md#contour-certification)中的严格几何保证。

生产降低验证 typed 引用存活、双向 side 所有权、SC 与成员链连通、identity 闭合、归一化 model-side 唯一性、活动材料、坐标及集合上限。单个 identity 闭合 span 也可通过结构准入。完整 closure graph、selector 和成员顺序均保留。数值溢出、错误所有权、重复 model-side 与资源耗尽在发布前拒绝。

生产 renderer 消费零面积 outer、双向内部闭环、quadratic 分支树、outer antenna、多根边界、交叉、重叠、不同 identity 的同坐标接触、嵌套或重叠 holes，以及进入真实 hole 的 arm；这些类别不要求简单轮廓证明。消费者仍检查全部实际数值域，并在输出分配前准备有界的完整扫描线程序。

原版 `5987E0` 仅按 outer 包围盒选择 Face 的物理块，holes 不扩大块集合。在已访问块内，`5A2150` 按保存顺序先发射 outer，再发射全部 holes。`59D350` 遇到两侧均属同一 Loop 的 Model 时执行 flush，不发射该 Model；这些内部成员仍参与 Region 查询。

发射和查询具有不同语义。路由边进入同一排序 crossing 流，再由 `5DEB60` 两两配对成 span；因此，有路由点的块内，嵌套或重叠真实 holes 可以产生 XOR 岛。无路由点的块使用 `5DFC00` 中心查询：`5A1CF0` 要求命中 outer，且排除命中任意 hole 的情况。块中心落在内部 Line 上时，该路径可省略整个块。裁剪与单像素请求保留相同的物理块行为，不能用统一 polygon union 或 even-odd 算法替换。

Paint 延续既有缓存策略，从坐标导出 gate。Shape、剪贴板借用及显式 Region 查询包保留保存的 Region、Loop、Model gate。空 outer 配正面积 stale 保存框仍不准入。两条投影路径都不修改 archive、cache words、稀疏 identity、suffix 或 selector。

扫描线实现保留原版 quadratic 采样、original-span 探测及 24.8 crossing 算术。奇数 crossing 在发布前拒绝，不复现原版无检查的 `active[i + 1]` 读取；这是现代安全边界。共享 graph、采样点、work 和 storage 上限继续生效；简单性证明耗尽不再是生产绘制门槛。

## 仿射块包围盒

仿射 `VectorRenderContext` 提供正向矩阵及逆矩阵。`clipboard_transform_bounds` 依 LT、RT、LB、RB 顺序变换四角，保存 binary64 坐标，取极值后逐边向零截断。旋转、反射、剪切均使用全部四角；非有限结果及超出 signed32 的转换拒绝。返回 router 的 raw block 边界与量化点还须满足绝对值小于 `2^30`，以保证相邻点探测和 signed 差值安全。

对目标块 `B`，router 先算逆变换包围盒 `R`，再对整个 `R` 做正向包围盒变换得到 `Q`。公共 halo 为：

```cpp
base = depth < 8 ? 0 : trunc(base_scale * (mode == 4 ? .75 : mode == 2 ? .5 : 0));
halo = base + (Q.right < B.right || Q.bottom < B.bottom ? 1 : 0);
R.right += halo;
R.bottom += halo;
```

两次加法均检查范围，left/top 不变。矩阵量化、材料查询与 cache 消费者选择仍有各自合同；该块变换不代表所有公开编辑工具和 source-copy 路径均支持一般仿射。

## 选区与手势 carrier

原生选区绑定区分坐标 DPI 与实际 bitmap DPI。Smooth、NodeFlags、Clear、Gray、COPY/MoveImage 及冻结 Line 工具选区使用 document DPI；JointLine、LineWidth 菜单使用当前 owner DPI。公共 `5C76E0` scope 保存：

```cpp
forward = b64(b64(coordinate_dpi / actual_mask_dpi) * 16);
offset = floor(b64((selection_origin - owner_origin) * forward));
```

两轴独立计算，显式 carrier 尺寸必须匹配实际 bitmap。`GetExtentRect` 给出活动范围；与逻辑 clip 的正面积交集替换该范围，SDK 求交失败则保留原范围。State2 保持整数平移后乘16；state0/1 和 marked 分支跳过 bitmap 绑定。显式 owner-local bounds/mask overload 保留固定 raw16 输入合同。

编辑命令允许有限正 owner DPI 独立于 document DPI，子级保持 native16，并继续执行原有 family、scalar 与资源约束。JointLine、LineWidth 物理参数取 owner DPI；LINE/CURV、Shape、Polyline 命令宽度取 document DPI，显式几何 builder 仍使用调用者提供的 DPI。Damage 按原生 child/owner 比例换算，再应用一次 owner 位置。

新建手势 Temp 保留 document DPI，child DPI 为 `b64(document_dpi*16)`，尺寸逐轴取 page 与 owner 的最大值，原点为 `trunc(owner_origin*b64(document_dpi/owner_dpi))`。Brush/Eraser 采样仍减 target owner 原点。进入 Temp 的 Polyline 包额外平移 `16*(target_origin-Temp_origin)`；直接 Vert 输出与 Shape 包保留 target-local 坐标。

Stylos 的钢笔、矢量橡皮和作画范围工具复用文档已有的 Temp。宽、高各自取保留尺寸和当前作画层尺寸的最大值，每次绑定都按 Temp 与作画层的 DPI 比例重算原点。松笔后清空临时线和像素，保留扩大的尺寸。重开 DGA 时才从页面建立新附件。主位图属于矢量 Temp，文档另有独立的 TempRaster。Win32 绑定函数是 `0x53D1A0`，Mac i386 是 `0x25B050`。

接线和线宽的位图范围使用 `owner_dpi / temp_dpi × 16`；每轴原点为 `floor((temp_xy − owner_xy) × scale)`。平滑的比例相同，原点为零。无选区的轴向矩形在接线和平滑中直接按 16 倍换算各边，在线宽中先加 Temp 与当前图层的位置差再换算。有选区的轴向矩形先从选区复制实际位图，再走位图分支。手绘范围与选区相交时按整数 DPI 比例处理选区像素。


Brush 和 grouped Paint Eraser 创建 owner 四倍尺寸、四倍 DPI 的实际 bitmap；ordinary/Select Eraser 借用新 Temp bitmap。绘制和 trace 使用 `b64(b64(TempDPI/bitmapDPI)*16)`。Brush/Polyline clip 边界独立计算 `trunc(raw_edge*b64(bitmapDPI/TempChildDPI))` 后应用原生 halo；不能改用除以已舍入绘制比例。

选区清理比较实际 bitmap DPI。目标 DPI 较低时跳过；否则整数复制因子为 `trunc(b64(destinationDPI/selectionDPI))`。仅访问 source 工作矩形与物理 carrier 的交集，零像素清理已分配目标块内对应的整数 tile，随后优化空块。Brush 使用 Temp 原点以及 bitmap clip 各边除4的工作矩形；Eraser 使用 target owner 原点。清理因子与绘制比例相互独立。

Region mask 查询保留两个比例：saved bbox 沿选区 scope 映射，几何比例使用 `b64(topologyDPI/bitmapDPI)`。Raw offset 为零时使用 NULL-matrix reciprocal 路径；否则先乘倒数，再按 `trunc(b64(-offset*b64(1/geometryScale)))` 整数像素平移，即使平移截断为零也保留矩阵。逆变换块边界保留 roundtrip 右/下 halo；曲线步长先存储 `b64(bitmapDPI*geometryScale)`，再乘步长常量。显式 legacy raw4/raw16 stencil 调用保留整数平移 profile。

`VectorEraserPacket` 借用具有独立物理尺寸的 mask，新增 `mask_dpi` 保存实际 DPI；零值使用 owner DPI 乘 `mask_scale`。Bounds 仍按明确的1x/4x `mask_scale` 转为 bitmap 像素。`FrozenVectorEraserStroke` 保存 producer 的实际 DPI。C++ 调用方须重编，CEL/PFF wire 不变。

Grouped Eraser 保留原版 converter context 作为是否创建 history 的判定及返回 damage。确需 history 时，typed 快照范围另并入本次实际修改 Model 的旧、新保存框，避免捕获的 Region 引用原 context 外已经删除的几何。这是现代发布安全措施；通用 partial-history collector 以及空 context 不创建 history 的行为不变。

## Source-copy 矩阵

`63B950` 从实际 source/target child 与 owner 构造一个可缺省矩阵。设 child DPI 为 `Ps/Pt`、owner DPI 为 `Ds/Dt`、原点为 `Os/Ot`，一般分支为：

```text
rs = trunc(Ps / Ds), rt = trunc(Pt / Dt), q = b64(Pt / Ps)
p' = q*p + b64((Os*rs)*q) - Ot*rt
```

整数乘积与坐标检查有界范围。Child、owner DPI 分别相等时只使用 `(Os-Ot)*rt`；原点也相等则矩阵缺省。显式 identity 仍视为存在，因为它会重建材料与宽度字段。共享 Paint copy 要求所有 mapped child pair 产生完全相同的可缺省矩阵，否则缺少原生 Plane 指针序，原子拒绝。普通 Vert/Ruler/Shape copy 使用各自 child pair。外来剪贴板导入保留独立的原生 retag 行为。

一般矩阵变换端点、quadratic control 与活动 CP 点，然后统一向零取整；直线 control 从变换后的整数端点重建。LC 半宽为 `f32(old_width*sqrt(sx*sx+yx*yx))`，width-profile payload 保持原值。反射本身不反转 selector、side 或 CP lane；directed selector0 另按自身规则反向。查询矩形变换原保存框并集的全部四角，新输出 cache 从复制后几何重建。

渐变与 Texture copy 使用已恢复的材料变换，包括退化轴、径向采样重建、F32 存储及新材料所有权。Texture 像素独立复制，不重采样。不需要逆矩阵的 copy leaf 允许有限奇异矩阵；需要 inverse 的 renderer 保留独立非奇异准入。明确传 NULL matrix 的 selected Temp release 保持 raw 几何与宽度，即使两端 DPI 不同。

普通 Line/Vert owner 含有 Pure child 时，浮动写回历史使用完整内容快照。原生 VecDraw 只恢复 Vert child 列表，会留下新增的 Pure 曲线；快照同时保存 owner 池、child 列表和 allocator H，Common 属性保持 live。发布与回放均重建同 owner 历史基线。这是有界重建安全修复，不声明原版 Pure Undo 行为。

## 显示与图像消费者

无 floating、reference、MotionCheck 的普通 `PreviewScene` 在实际 owner 尺寸、深度、DPI 下准备色 cache。Line/Vert 使用正式 Raster8/Common-color producer，Paint/Select/Temp 与 Ruler/Shape 使用对应 cache producer。完整 hidden child、几何及资源准入先于终端。同 DPI 正常转写；非同 DPI color32/64 不写目标像素，因为原生 `63E860` 缩放分支只消费 source1，下层保持可见。

直接 `62F4A0` 图像消费者使用 page 尺寸、实际输出深度，以及 `b64(b64(ownerDPI/targetDPI)*16)`。非零 owner XY 进入分阶段矩阵和 inverse，最后以 XY0 转写。既有 Line image 请求保留1x/4x采样与 root terminal；normal2 `DocumentData::composite` 对 mixed-DPI Line/Temp/Paint/Select 使用联合 Line/Face 程序。`composite_pixel` 保留相同材料相位和完整物理块采样，仅将发布 clip 限为一个像素。normal2 Line/Vert/Temp 合成按 BYTE/WORD alpha 乘法应用一次 owner 浓度0..100，再沿既有 straight-over 顺序合成；单像素路径使用相同终端。能力检查沿此合成 profile，资源输出保留独立的原生请求 profile。缺失 direct carrier、损坏 hidden record 或预算耗尽会失败，不静默漏掉已准入的层。

Ruler/Shape 图像输出仍走 owner-local cache 和非同 DPI 无写入终端。显式 reference、MotionCheck、floating overlay、公开 generic renderer 和独立 Paint image flag/family 矩阵保留各自合同。

## 保留边界与证据

编辑域保留 native16 child metadata、有界坐标和原有 target family/scalar 约束；copy leaf 与导入源通过实际 child pair 矩阵接收有限 child DPI。新建文档从页面初始化 Temp。CEL 单独保存画稿，临时几何和指针事件流属于当前会话。已持有 bitmap 的调用者可通过冻结 Eraser 包提供实际尺寸与 DPI。UI 和原版 runtime parity 仍是独立验收项。

依赖原生指针序的跨 pool page 操作原子拒绝。`562DD0` 从独立分配的 page base 与 slot 计算地址；CEL 保存 identity，不保存 page base。对序列化 ID 排序无法恢复堆地址序。释放顺序可能改变 runtime H 与 pending Region 处理，没有独立的顺序无关证明就不能替换。

静态来源为 PaintMan 6.6.0 x86 PaintMan及SDK ASM。Face：`5987E0`、`5A2150`、`59D350`、`59F640`、`5DEB60`、`5DFC00`、`5A1CF0`；仿射：`5E0340`、`5DCF20`、`5DCE60`、SDK `RCMatrix2D::MultiplyBound`；scope：`5C77E0`/`5C76E0`/`5C7F90`/`53A570`；carrier：`541250`/`543560`/`53B9B0`；cleanup：`5E8700`/`5E7BD0`；copy：`63B950`/`5D16B0`/`5D17A0`/`5D1190`/`5D0400`、SDK `GetScale`；显示/image：`651080`/`62D940`/`63E860`/`440500`/`62F4A0`；pool：`562DD0`。

行为测试为 `vector_coordinate_routes_contracts`、`vector_boundary_source_copy_contracts`、`vector_native_face_topology_contracts`、`vector_affine_context_contracts`、`vector_zero_area_line_hole_contracts`、`vector_mixed_hole_contracts`、`vector_line_cache_contracts`、`vector_node_flags_contracts`、`vector_line_smooth_command_contracts`、`vector_brush_stroke_contracts` 和 `vector_eraser_stroke_contracts`。独立几何与采样网格 literal 检查完整 RGBA；构造 CEL 检查成员、cache、wire 保留、保存重开及公开工具行为。Typed Undo/Redo 另有 receiver-owned suffix、H 和 Border discovery-order 合同。这些是基于静态证据的重建测试，不是原版 runtime 像素、x87、UI、Windows 或 FreeBSD 验收。
