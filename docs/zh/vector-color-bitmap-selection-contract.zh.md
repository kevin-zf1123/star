# 矢量颜色位图选区

```cpp
bool can_select_vector_color_bitmap(const DocumentData&,
    SelectionColorCommand) noexcept;
RegionSelection select_vector_color_bitmap(const DocumentData&,
    const RegionSelection&, SelectionColorCommand, Pixel reference,
    bool additive_space = false, bool minimum_width = false,
    std::stop_token stop = {});
bool Document::select_vector_color_bitmap(SelectionColorCommand,
    Pixel reference, const std::string& label,
    bool additive_space = false, bool minimum_width = false,
    std::stop_token stop = {});
```

这些 headless API 根据当前矢量 plane 生成位图选区，提供原版 `VecselectType` bit 0 置位时使用的位图 producer。Color 和 NotColor 替换选区，ColorAdd 添加，ColorSpace 使用显式 additive 修饰参数。调用方通过 `minimum_width` 捕获全局最小宽度偏好。

## 来源与谓词

命令查询要求当前 owner 和 plane 可见、plane 属于矢量 family，且 owner 不带辅助 bit `0x40000000`。ColorSpace 还排除 opacity mode 4。owner/plane 的 busy 和 selected 标志不参与查询。执行入口接受已解码 Line/244-Line、Paint/Select 和临时 Line owner，当前子级可以是 Pure-Line、Vert-Line 或 Face；opaque 来源和不支持的封装被拒绝。

LC 选择使用当前 plane 的正向 LC 列表及其原始逻辑 Color64，打包方式为 `AAAABBBBGGGGRRRR`。Vert plane 的 common color、density 和 alpha 大小不替代 LC 颜色。只有命中的 LC 被投影为保存的绘制几何。投影前验证来源图的 identity、ownership 和 attachment；未命中且宽度不受支持的 LC 不进入 renderer。

| 对象 | Color / ColorAdd | NotColor | ColorSpace |
| --- | --- | --- | --- |
| LC | 完整 Color64 相等 | 完整 Color64 不等 | 原始 Color64 超出 YIQ 阈值 |
| Solid Face | Face bit 0 置位且完整 Color64 相等 | bit 0 为零，或 Color64 不等 | 原始 Color64 超出阈值 |
| Gradient Face | false | true | 任意原始渐变 stop 超出阈值 |
| Texture Face | false | true | 任意有 backing 的逻辑来源像素超出阈值 |

共享的[光栅颜色谓词](../raster-color-selection-contract.md#colorspace)规定归一化、运算次序和严格阈值。Solid 与 gradient 测试读取 WORD alpha。Texture 测试先执行原版逻辑 Get32 转换，包括对 64 位来源取每个 WORD 的高字节，然后读取 BYTE alpha。因此 alpha WORD 1 在渐变谓词中有效，在纹理谓词中变为零。

渐变 position、轴、type 和 dither 字段不参与查询。侵入式 stop ID 必须存活，且不能跨 gradation 共享，保证保存顺序对应原版加载后的链表。纹理变换和游标模式同样不参与查询。纹理来源接受 canonical 1/2/8/16/24/32/64 位存储及稀疏图像；缺块和逻辑尺寸外的物理 padding 不贡献像素。材质一旦命中，就选择整个 Face Region。

负 Face material 引用不会命中 ColorSpace。未知 Face 低 nibble 保留 loader 初始化的零颜色和空材质字段。bit 0 仍控制其颜色谓词，所以未知奇数 kind 可以匹配零 Color64。只有精确低 nibble 2 和 4 会在归档加载时安装 gradation/texture 指针；其他 kind 的默认整数 material ID 0 表示空字段，并非池索引 0。非法图像封装被拒绝，不解释为合法的空图像编码。

## 绘制与坐标

producer 分配页面尺寸、页面 DPI 的临时 1-bit 表面。Replace 先清除选区状态、原点和 backing，同时保留旧载体尺寸。Add 保留旧选区和原点。每个命中对象分别把保存的 LC 或外层 Region bbox 各边先计算 `ratio = binary64(ownerDPI / childDPI)`，再对 `binary64(edge * ratio)` 向零截断，再平移 `owner.origin - selection.origin`，最后与平移后的页面和临时位图物理矩形求交。

每个对象使用自己的投影 clip；每个 clip 在 256 像素物理块边界处分片后再创建绘制上下文。几何使用固定 raw scale 16 和 owner 到 selection 的整数平移，与 bbox 的 DPI 比值相互独立。child position 不构成另一次几何偏移。clip 不膨胀。页面 DPI 为 144 时，曲线采样步长为 72 raw units。

命中的 LC 按来源正向顺序绘制。alpha WORD 零清除覆盖位，任意非零 WORD 置位；后续透明 LC 可以擦除较早的不透明 LC。Line 多边形 writer 包含右侧 span 端点，并保留原版仅由游标产生的空块分配。可选最小宽度为 raw Float32 `9.600000381469727`，位模式 `4119999a`，默认值为零。两种设置都保留原始保存 gate 和端点 profile。

命中的 Face 直接填充原始 span 的 Region，包括 hole 和保存的 Loop/MC gate；材质 alpha 和纹理采样不遮挡该填充。Face 多边形 writer 使用单独的右侧半开规则，中心谓词确认的 no-point 块使用半开 RectFill。命中对象共享位图，但每个上下文重新初始化游标。此路径不经过 RGBA owner cache。

## 发布与保留载体

无匹配对象或临时位图 extent 为空时，Add 不变，Replace 清空。非空 extent 在原版外层写锁仍存活时计算，因此发布前页面临时位图的每个块都存在。producer 把紧致 extent 交给 direct-mask 路径组合，不使用 ShrinkType validator 或 Optimize。

操作矩形与 `page - selection.origin` 求交，独立于来源和目标存储尺寸。Replace 的保存 bounds 保留该准入矩形，Add 则与旧 bounds 求并。实际位操作分别裁剪到页面临时位图和保留的目标载体。因此当旧载体小于页面时，保存的选区可以非空，但没有可访问的选中位。

1-bit CopyAll 要求来源与目标尺寸相同，且请求覆盖双方完整表面；否则 Copy 保留目标载体并执行普通块/行路径。裁剪后不足 256 像素宽的 piece 会执行末尾 NextY，即使已越过来源逻辑底边，只要该游标仍位于目标内。来源 128×256、目标 128×512 时，完整来源 Replace 保留 `(0,0)` 和 `(0,1)` 两块，后一块全空；同输入对活动选区执行 Add 时使用 OR，只保留来源有 backing 的 `(0,0)`。

页面为 4×4、旧载体为 260×4、旧原点为 `(-255,0)` 时，Replace 以零原点绘制并复制到保留载体。Add 保留原点，平移后的页面从 x 255 开始，已超出临时位图的 x 范围 `[0,4)`，所以保留旧选区。

Document adapter 通过选区编辑路径结算浮动内容，并把结算和位图历史分组。全部历史分配先在私有 Document 中完成；校验实时 generation、admission、选区和浮动 identity 后，再以不抛异常的 swap 发布。失败、观察到取消或过期重入时不发布候选。每个准入调用都记录选区历史，包括空结果。纯选区操作保留普通画稿 dirty 状态。

## 限制与证据

生成器检查载体尺寸、分段长度和子平面数。源数据解码、几何准备、原始线段路由、纹理解压与扫描、位图边界计算和结果合并共同核算存储和工作量。这些属于 rebuild 资源策略。调用方须串行化对借用来源的修改。

这些 API 负责位图生成及其选区历史。自由函数位图 producer 保留 vector flags，不改写 primitive marks。独立 Document 发布和未配对的选区回放按[矢量指示合同](../vector-indication-contract.md)，使用当前偏好刷新全局指示。颜色 primitive-mark 选择采用自己的 producer 和发布规则。菜单和偏好集成单独处理。CEL/DGA/PFF 布局保持现有格式；新增 C++ API 要求消费者重建。

静态证据为PaintMan 6.6.0 导出。`676DB0` 起于 PaintMan Win32，LC 遍历从 `6770E0` 开始，Face 从 `677351` 开始，位图 extent/发布在 `677710`。查询 `674D60`、WORD/BYTE ColorSpace adapter `674F00`/`674E70`、纹理扫描 `674F70`、bbox 转换 `61F9A0`、direct-mask 组合 `616490` 和复制 helper `615B30` 规定其余边界。Face loader 在 `598B08` 初始化材质 union，仅装载精确低 nibble kind。1-bit Copy 位于 rcwCmn Win32 的 `10571602`，CopyAll 相等条件在 `10571648`。

行为测试覆盖独立的完整 LC/Face 位图字面量、全部普通 Pure/Vert alias、透明覆盖、owner/child DPI 映射、扩大和裁小的载体、来源/目标 Copy 拓扑、渐变/纹理谓词、选区历史，以及分配触发的失败、重入和取消。共享 Region 与 Line bit-renderer 测试覆盖抽取后的 sink 和已有 profile。

```sh
cmake --build build/macos-arm64 --target PaintMan paintman_selection_vector_color_contracts paintman_selection_color_contracts paintman_selection_contracts paintman_vector_region_probe_contracts paintman_vector_bit_mask_render_contracts paintman_document_history_contracts paintman_floating_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(selection_vector_color|selection_color|selection|vector_region_probe|vector_bit_mask_render|document_history|floating)_contracts$'
```

证据结合原版代码静态分析和本地 core 执行。原版运行时、Windows、鼠标控制和实体笔验证不在此范围。

统一[Document颜色命令](selection-color-command-contract.zh.md)已为其认证profile接通native query/branch分派、私有发布及unpaired selection/floating历史。此显式producer仍沿既有准入和资源边界；local vector-owned结算及tool-command捕获仍独立。
