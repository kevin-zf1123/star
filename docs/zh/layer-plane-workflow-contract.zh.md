# 图层与平面工作流合同

## 所有权与 API

```cpp
std::vector<std::uint32_t> new_layer_families(const Document&);
Layer make_layer(const BaseInfo&, const LayerCreateOptions&);
Plane make_plane(const Layer&, std::uint32_t family, Bytes name,
                 std::uint64_t color, const AdjustParameters&);
bool Document::edit_layer_plane(LayerPlaneOperation,
                                const ElementConvertOptions&,
                                const std::string& label);
bool Document::set_adjust_parameters(std::size_t layer, std::size_t plane,
                                     const AdjustParameters&,
                                     const std::string& label);
```

`Document` 负责发布、浮动内容确定、历史和 dirty 状态。独立转换与合并 worker 在候选副本上完成准备，仅成功时发布。需要 Undo 的调用者使用 `Document::edit_layer_plane`；独立 worker 不创建历史。

新建对象通过 `insert_layer` 和 `insert_plane` 发布，其历史保留插入对象的 identity 以及之后的 detached 状态。转换与合并发布一组结构／载荷交换。Undo 恢复源对象及其 identity，Redo 复用替换对象的 identity。保留对象保持当前名称、不透明度和可见性。转换或合并前的浮动内容确定属于同一组历史。既无内容变化也无浮动确定的操作不产生历史。

这些 API 要求对公开文档图串行访问。UI 对话框持有文档，在发布前检查激活对象、选择和 generation。Frame 与 Vanishing Point 设置还通过现有独占模态会话借用文档。`Document` 私有历史布局变化要求 C++ 消费者重新编译；CEL 格式不变。

## 新建与转换

### New Layer 与 New Cel

New Cel 提供初始图层类型和 32/64 位颜色精度，分别记入 `Data/CelNewLayerType` 与 `Data/CelNewLayerBitCount`；初始默认类型为 2 值彩色。New Layer 在 `Data/NewLayerDlg` 下独立记忆类型、名称和精度。New Layer 插在当前层后面。候选过滤排除已有的 Frame 类型；已有 Paint owner 时排除三种 Paint 类型。成功打开或保存的路径决定原版运行时文件类型：未命名为 0、CEL 为 1、DGA 为 2、其他图像为 3。DGA 排除三种 Paint；未命名或其他图像已有 Draw 时也排除 Paint；CEL 则允许 Paint 与 Draw 共存。归档的 DGA 标志独立于该运行时类型。

| 图层 family | 初始平面顺序 | 专用行为 |
| --- | --- | --- |
| `0x10000100` 普通光栅 | `0x10000001` | 一个普通光栅平面 |
| `0x11000800` 2 值彩色 | `0x12100001`, `0x11110002` | 颜色平面在前，两平面均使用 mode 5 |
| `0x11001000` 色阶彩色 | `0x12100001`, `0x11110001` | 颜色平面在前，两平面均使用 mode 5 |
| `0x21200000` 矢量彩色 | `0x22100001`, `0x21110001` | 独立 Border 和空 typed pools |
| `0x18004000` 光栅指示 | `0x10000001` | 一个普通光栅平面 |
| `0x10008000` 光栅选区 | `0x10000001` | 深度 1、图层不透明度 50、平面固定色 `0xffff00007fff0000` |
| `0x40001000` 画框 | `0x40001008` | 原点画框、缩放 100、角度 0 |
| `0x40020000` 消失点 | `0x40000080` | 空点列表、角度间隔 5、不透明度 50 |
| `0x40000200` 调整 | `0x40000010` | 对比度、色阶或色调曲线 helper；图层 restore 字段为 0 |

第一个平面是当前且选中的平面。特殊平面的共同宽度、高度、深度为零，DPI 来自 owner。新建 Adjust 在插入前完成 helper 配置。新建 Camera Plane 同样先完成设置对话框再发布；取消这两个对话框都保持文档图和历史不变。

### Stylos 矢量作画（DGA）

在“新建画稿”中选择 Stylos 矢量作画图层，会创建 32 位矢量线图层（`0x22100000`）。Win32 原版由 `0x60F1A0` 选择图层类型，`0x612580` 构造图层，`0x619C60` 调用 `0x6290A0` 创建各平面。重建函数 `make_stylos_vector_drawing_layer` 创建六个空矢量记录池，初始最高编号均为 −1。它读取 `ColorTracePlaneNum` 和六个 `ColorTraceColorN` 颜色值，按索引降序追加颜色描摹线平面（`0x21220001`），最后追加并选中使用 `MainLineColor` 的主线平面（`0x21210001`）。默认顺序为蓝、绿、红、黑。各子平面的宽、高和位深为零，分辨率为作画图层的 16 倍。首次保存默认选择 DGA。

### New Plane

公开候选集与初始化拓扑不同：

| Owner | New Plane 候选 |
| --- | --- |
| 2 值／色阶彩色、光栅指示 | 普通光栅 |
| 光栅 Draw/Modify | 2 值线条或灰度线条 |
| 矢量 Draw/Modify | 矢量 2 值线条、矢量灰度线条、光栅 DetailLine |
| 矢量彩色 | 矢量主线、矢量灰度主线、矢量颜色、普通光栅 |
| 画框 | 摄影画框 |
| 调整 | Adjust helper |

普通光栅、光栅选区和其余特殊 owner 没有公开 New Plane 操作。旧 catalog 残留 `0x20000100` 在当前 native reader 中仍作为 opaque 数据保留。 `new_plane_families` 对这些 owner 返回空候选列表。

family 带 `0x10000` 位时追加到末尾；带 `0x20000` 位或恰为 `0x22100001` 时插到头部；其他平面插在当前平面之后。光栅线条类型 `0x11210001`、`0x11220001` 和 `0x11240001` 使用 owner 的八倍尺寸与 DPI，三者均为 1-bit 存储、mode 1。灰度线条的角色名称不选择 8-bit constructor；载入归档或克隆平面时仍保留显式存储深度。

### Copy Plane

`Document::copy_current_plane` 在 owner 为 runtime-operable 时，追加新的空 Vert（`0x21210001`/`0x21220001`）、Ruler（`0x40000001`）或 Shape（`0x40000002`）子平面。它复制源 common metadata，并追加原生名称后缀；新对象 mode 为1、ordinal 为-1，runtime identity 重新分配。公开 query 排除两种 Pure、两种 Paint 和 Border；源 visibility、busy、selected 本身不禁止 Copy。

矢量 Copy 槽 `634B60 -> 60D4B0` 只复制 common metadata。新子平面的所有权与命令列表保持 constructor-empty，owner 共享图、pool H 和源 payload 不变。AddPlane history 删除及恢复同一个新 child identity；入口沿用既有 Plane Copy 动作，加载后的 owner 仍保留原生 runtime-operable 分类。

### Convert

转换按集合顺序收集选中、可见且非 inhibited 的源对象。Layer 目标为普通光栅、2 值彩色、色阶彩色和光栅指示。普通光栅目标可选 32/64 位精度，其余目标使用 32 位。仅当源与目标 Paint family 相同，默认角色 Color 平面才进入目标 Color 槽；其余源内容进入目标 Line 槽。替换对象插在已解析源图层之后。只有单源继承源原点，多源从 constructor 的零原点开始。Paint 转 Paint 强制移除源对象。

Plane Convert 提供 family、名称和保留源对象控件，不提供独立精度控件。普通光栅替换平面继承 owner 深度；专用线条类型保留 1-bit constructor 存储。替换对象追加到末尾。单源时排除相同 family 目标，Paint 角色候选还按选中源的类别过滤。

矢量转矢量平面移除源；矢量转光栅遵循保留源选项。光栅 Paint 转换通过强制保留单个默认角色平面来保护该角色；多源转角色目标时移除源，多源转普通目标且包含默认角色时保留源。UI 控件和核心执行共用这些规则。

光栅转换同时按源和目标 subtype 分派。线条源转普通目标时使用 packed 8×8 覆盖率、阈值 127 和固定颜色。游标定位使用实际 child/owner DPI 倍率，包括 Merge 产生的非八倍子平面。每个源图块只贡献完整八列／八行组；扫描使用实际行跨度，并保留目标图块 backing 内原始指针的跨行写入。越过实际 backing 的写入原子拒绝。普通转换从目标读取 AlphaCopy，从源读取白色透明。矢量转换在目标 DPI 下调用单子平面的 affine materializer，不依赖普通显示的准入条件、owner 不透明度或光栅 sibling。直接二值 sink 保留正序 Line、透明 Line 清除、原版 cursor 行为、四分之一曲线采样步长与强制最小线宽。普通Text/Indication转换可显式选择下述独立target-DPI mask consumer，不消费普通显示缓存。

### 普通 Text 图层转换

`ElementConvertOptions::text_fonts` 默认 `ElementConvertTextFonts::None`，保留既有兼容缓存路径及其对原生布局显示缓存的拒绝。选择 `Qt` 后，普通 Text `40000800`、Indication `48040800` owner 的精确 `40000004` child 使用独立路径。公开 Plane Convert 候选门控不变，这些专用 owner 不增加 Plane Convert action；其他 owner family 下的 Text 仍不属于此新 profile。

Headless 入口为：

```sh
paintman_process input.cel output.cel layer-convert --convert-family general --depth 64 --text-font-backend qt
paintman_process input.cel output.dga layer-convert --convert-family indication --keep-source 1 --layer 0 --text-font-backend qt
```

必填 `--convert-family` 接受 `general`、`binary-color`、`gradation-color`、`indication`。General 支持32/64位，其他目标固定32位。未提供 `--layer` 时保留文件保存的 owner 选择及原版可见/禁止门控；提供零基 `--layer` 时只选该 owner，不要求存在 current child。完整 CEL/DGA 编码后才原子替换文件；参数、字体不可用及较晚 Text 格式失败均保留输入和既有输出。

字体在实际消费 Text child 时才创建，遵守[字体后端主线程/application生命周期合同](text-font-backend-contract.zh.md)，整个请求共用字体实例及累计mask预算。独立字形和指示线 mask 按 **target offscreen DPI** 测量字号及几何，先将 `sourceOwnerOrigin + childAnchor` 整体乘 `targetDPI / childDPI`，再向零截断。源 owner 几何必须适于建立目标页面，不使用 Raster Export 对未消费 owner 几何的豁免。显示缓存、源 payload 和字符串 suffix 保持不变。

原版 `63C210 → 642010(destination,100,0)` 直接写目标，不建立整页临时图或 ChangeResolution2。先写字形 ink，再由指示线 ink 替换，包括已不透明的目标。RGB 取 COLORREF 低字节，64位存储各通道乘257，alpha 全不透明。Owner/child浓度、opacity mode、固定色及 Adjust 表不改变此 terminal。整层转换按保存顺序消费 children，包括隐藏、禁止和未选中的 child。空 Text 仍可绘制已启用的指示线；白色 mask 样本保留原像素，因此后续空 Text 不擦除先前 ink。即使全白，也保留 `(0,0)` 及裁切 mask 访问块，不增加尾 cursor 块。

显式路径消费 Text 时，普通目标保留 constructor 宽高/DPI，取当前入选源（否则最后入选源），不按字形或 raster allocated bounds 扩页。按 target plane 外循环、source owner/child 保存顺序执行。单源先提供 raw origin，但每个 Text 写完立即将目标 raw origin 置 `(0,0)`，不移动已有 backing；后续 raster child 使用更新后的 origin。目标 position Length 保留原生默认 `{0,-1,0}`，不复制源 Length。Keep-source 与 Undo 保留源 typed 值和 identity。

文字准备和渲染共同核算存储、工作量和补齐后的遮罩像素。图像生成与历史暂存另行计数。字体失败丢弃转换候选并保留旧Undo/Redo；下文的独立dialog前Alpha reset仍先于Document staging执行，因此live mode4重置在后续字体失败时仍生效。Qt metrics、fallback字形与线像素是现代适配结果，不是原版GDI golden。

## Merge Same

Layer Merge Same 按 exact family 扫描整篇文档，包含非相邻、隐藏和未选中的源。最早的层保留，带 `0x40000000` 位的 family 排除。普通光栅与光栅选区将源内容写入保留层的首个平面；其余受支持光栅与矢量 owner 追加源平面外壳。光栅依据源已分配图块的范围扩边，包括全零 backing、负坐标原点和八倍子平面尺寸；完全稀疏的源不贡献范围。矢量扩边使用最近发布的 shadow-cache 图块范围，`PreviewScene::publish_vector_cache_extents` 在不修改历史和归档的情况下发布该范围。隐藏或未重新渲染的 owner 保留之前的缓存状态。

Plane Merge Same 只扫描当前层。按 exact family 分组；family 带 `0x00200000` 位时，还比较完整 Color64。每组最早的平面保留，选择和可见性不参与源发现。

plane DPI 相同的光栅转写从源 mode 4 判断 AlphaCopy，从目标 mode 5 判断白色透明。AlphaCopy 绕过白色透明。packed32 源采样、32/64 位独立舍入、低位深合成和 gray16 转换使用现有 native copy 算术。CommonCopy3 在像素判定之前分配目标 backing；只有低位深源分支会在最后像素之后继续推进游标，并可能分配额外图块。低位深目标在请求矩形内执行三段复制，包括稀疏内孔。Merge 使用源图块范围，范围为空时跳过；Convert 即使源完全为空也处理完整目标请求。16 位临时图区分 CopyAll 的全零初值与 forced-copy 的透明白色；24 位临时图以白色初始化，8→24 位复制采用反向灰度。零 alpha 源的隐藏 RGB 仍可影响 16/24 位输出。

不同 DPI 的光栅转写通过原版 ChangeResolution2 暂存：源与目标矩形独立裁剪，依次按原版近似尺寸条件选择四倍、双倍、二分和四分 kernel，之后才进入一般重采样；小尺寸同尺寸请求也遵循该次序。通用路径采用 owner DPI 采样窗口、源白色透明与目标 AlphaCopy；专用线条路径使用整数 child-DPI 倍率和二值临时图。两者都先采样原始源，再按目标格式量化。快捷 kernel 按目标选择 packed32 或 packed64 getter；mode 0 使用整数桶（仅 1→1 位使用多数决），mode 1 使用面积权重与源 CalcPixelValue 槽。原版 64 位目标的一般缩放遇到非 64 位源时不写入；64 位源进入非 64 位一般路径时，CalcPixelValue 槽为空实现，packed 输出保留裁剪后源高度的初始值。这些原版不写入和空槽行为与正常颜色重采样分别建模。

矢量平面合并在同一图中转移 owner lists。源 Paint face 替换同一 Region 链上首个归属目标平面的 face，并清除自身 marked 位。图层合并为 pool 分配新 ID，同时重映射顶点、subcurve、model、line、loop、region、face、渐变、纹理、Border 引用和子平面 owner lists。光栅 companion 与矢量图分别转写。克隆矢量平面保留源 DPI。先按 plane/owner DPI 比例及目标旧原点重定位源图，随后整个图接受原版 raw16 扩边位移。所有已知引用一起重映射，原版跳过的 record 与 plane suffix 保留 raw；目标 envelope 保留，donor 独有的 envelope 尾部没有对应目标槽。

转换和合并先退出当前 Alpha 编辑模式，把所有 mode-4 平面置为 mode 1，不增加历史或 dirty。Convert 在模态对话框之前执行该步骤，因此 Cancel 保留 reset。New 和 Setting 不执行该 reset。之后的图准备在候选中完成；分配失败、畸形输入、无效尺寸或不支持的内容保持独立 Alpha reset 之后的文档图、浮动状态和历史不变。该原子失败策略与原版 Layer Merge Same 的 catch-and-finalize 路径不同；原版可能提交部分组和不平衡的 dirty tokens。

## 设置

Layer Setting 与 Plane Setting 都打开当前子平面的专用编辑器。光栅、矢量、ruler 和 shape 平面不因此获得通用设置对话框；既有 Property 命令独立保留。

| 平面 | 编辑器与历史 |
| --- | --- |
| Text `0x40000004` | 现有文字对话框、派生字形缓存和 typed text history |
| Origin/Camera Frame | 通过 Frame 会话历史编辑 typed 位置、缩放和角度 |
| Vanishing Point | 通过 Vanishing 会话历史编辑点列表、角度间隔、颜色和不透明度 |
| Adjust `0x40000010` | 八种已恢复参数 helper 的设置对话框及 plane-local helper history；六种无参数 helper 成功返回 |

Frame 和 Vanishing 在进入模态对话框前 Bind；Cancel 恢复 effective 参数并保留原版 owner dirty latch。未修改的消失点坐标保留单位、reference 和 selected marker。确定、取消或异常都会释放临时会话。

Adjust 存储 `u32_be kind`，随后为带长度的 helper payload。kind 1 是两个有符号整数。kind 2 包含最多四个 section，每个 section 为四个有符号整数和 binary64 gamma。kind 4 包含 interpolation、最多四条曲线，每条最多 32 对有符号坐标。编辑后的 writer 输出四通道／曲线，保留已知 wrapper、channel 与 payload 尾部。已载入的 Gaussian Blur（`0x200`）、Unsharp Mask（`0x1000`）、Hue（`0x2000`）、Color Balance（`0x4000`）和 Dust（`0x8000`）helper 同样提供原版参数对话框，payload 依次为 `f64 mm, i32 px`、三个 `i32`、三个 `f64`、三个 `f64, i32 keep`，以及 `i32 type, f64 mm, i32 px`。六种无参数 helper（`8, 0x10, 0x20, 0x40, 0x80, 0x100`）保留确切 kind 与尾部，Setting 成功返回且不打开对话框。未知、缺失或畸形 helper 保持 raw 并拒绝语义编辑。重建省略空历史项；原版 Settings 包装器在无参数 helper 成功返回后仍可能加入历史。参数不变时保留原始字节和历史；参数编辑只拥有 helper 字节，因此 Undo 保留当前名称与其他共同属性。

## 限制与依据

Decoded canonical 光栅存储和 typed native vector archive 支持混合 owner/plane DPI。畸形拓扑、opaque 未支持格式、无效图块布局和数值溢出在图发布前拒绝。光栅操作检查可寻址存储和访问计数。矢量编解码器检查字段宽度和列表长度。`Layer` 的缓存范围和 `VectorRenderContext` 的采样字段要求 C++ 消费者重新编译，两者均不进入 CEL。

目标 6.6.0 reader 跳过未知 section 尾部，保留这些字节不等于为未来格式赋予语义。对于子平面 DPI 不一致的矢量图，重建选择第一个非光栅子平面作为整图矩阵代表；原版选择取决于运行时指针顺序。标准相同 child DPI 情况下，每个候选的矩阵相同。候选原子发布有意替代原版部分失败时不对称的 dirty tokens。

Adjust 渲染为 Contrast、Level 和 Tone Curve 派生不可变 per-owner BYTE RGB 表，安全 identity 与拒绝 profile 见 [Adjust 渲染合同](adjust-render-contract.zh.md)。编辑及 native 保存重开独立于这些临时表保留 helper 参数。Frame/Vanishing 参数对话框不新增 Canvas 拖动工具。Windows 执行、6.6.8、实体设备、原版 UI 布局和原版像素 golden 不由这些 API 建立。

主要目标为 Windows PaintMan 6.6.0。

关键指令位置：`0x4373A0` 生成 New Plane 候选，`0x437AB0` 生成转换候选，`0x438010` 决定 Plane keep-source，`0x47DA50` 执行 Layer Convert，`0x47E6C0` 执行 Layer Merge Same，`0x481660` 执行 Plane Merge Same，`0x482380` 执行 Plane Convert，`0x62AE5C–0x62AE6F` 证明替换深度来自 owner。`0x4373A0` 完整函数生成的是 New Plane 选项，不能解释为 Paint 图层 initializer。Binary/Gradation 默认角色对由 owner initializer 构造，`0x437AB0` 则把它们加入转换候选。

路径分类器为 `0x43A7C0`，New family 消费者为 `0x436250`，无历史 Alpha reset 为 `0x4789C0`。`0x478040` 在 flag 非零时写 mode 4，零时写 mode 1；历史 plane-stack 正文的反向条件与原版 `neg/sbb/and 3/inc` 指令矛盾。公开线条分配入口 `0x629860`、`0x62C130` 传 depth 1 与 owner DPI×8。光栅 materializer 分派为 `0x63C210`，包含 `0x5EADF0`、`0x5EC960` 与 `0x5ECD60`；直接二值绘制为 `0x5EB050`。矢量重定位为 `0x63B950`，先复制后扩边为 `0x6345B0 → 0x620BD0 → 0x630270`。SDK ChangeResolution2 位于 `0x105474D0`，GetExtentBlock 位于 `0x10553DD0`。Adjust Settings 从 `0x634DD0` 经 helper `+0x20` 分派：新增对话框入口为 `0x658050`、`0x66CBB0`、`0x663360`、`0x65C540`、`0x65FCC0`；无参数 helper 使用 `0x651B20`。SDK 一般缩放源槽与低位深 setter 见 rcwCmn Win32 中 `ChangeResolution`、`CalcPixelValue`、`Set8BitColor`、`Set32BitColor` 导出；64 位 vtable 导出 `??_7RCVOffscreen64Bit@@6B@` 的 `+0x174` 指向空 base stub。

Text静态依据为PaintMan ASM947571–947589的`63C210 → 642010`、density100/mode0与立即归零origin，953184–953223的`63FB50` child遍历，以及205212–205253/205447–205620的`47DA50`目标几何与target-plane遍历。`640770`直接32/64位写在954809–954817/954933–954945。默认Length依据`60D370`的868478–868485及rcwCmn `RCLength()`的74109–74117。

## 行为检查

`tests/text_layer_conversion_contracts.cpp`覆盖字面32/64位mask字节、指示线替换、白块、四种目标、隐藏child准入、mixed-DPI锚点、默认Length、raster siblings间origin归零、页面裁剪、源/cache保留、一次Undo/Redo、失败保留旧Redo、独立Alpha reset及真实CEL/DGA/PNG CLI。macOS arm64七项focused全部通过：Text Layer Conversion229、字体22142、Text Raster Export67、不可用分支2、Layer/Plane225、Batch Operation251、Document History6018 checks。暂存diff空白及本地Markdown链接检查通过。公开`ElementConvertOptions` C++布局变化要求consumer重编；CEL/DGA schema不变。本轮不运行原版、UI suite、Windows、真实数位笔或鼠标控制，也不另跑完整无Qt配置。复现命令见英文合同；下方命令记录既有workflow/UI检查，不属于本轮Text转换执行范围。

`tests/layer_plane_contracts.cpp` 检查工厂与 native 字节布局、选中对象转换、角色保护、引用重映射、同 Region face 替换、负坐标边界、八倍子平面尺寸、混合位深／DPI 转写、原版重采样快捷分支、二值清除／阈值语义、缓存范围、畸形输入原子性、identity 回放和 CEL 往返。`tests/layer_plane_ui_contracts.cpp` 驱动生产动作与模态编辑器，包括取消、过期对话框、Text/Frame/Vanishing 设置与 New Cel。

```sh
cmake --build build/macos-arm64 --target paintman_layer_plane_contracts paintman_layer_plane_ui_contracts -j 8
ctest --test-dir build/macos-arm64 -R '^paintman_layer_plane(_ui)?_contracts$' --output-on-failure
```

[选区转图层命令](selection-layer-bridge-contract.zh.md)独立导出canonical bitmap carrier的bits和物理块presence，保留carrier DPI/raw origin；物化mask不受controller bounds裁切。它以单AddLayer追加选区层，保留live selection/floating及回放时较新selection，在全部结构准备后最终复核stop/currency。普通New Layer仍用既有插入规则，反向[图层转选区核心](layer-selection-bridge-contract.zh.md)另有live-carrier Copy1和selection-history合同，UI仍独立。
