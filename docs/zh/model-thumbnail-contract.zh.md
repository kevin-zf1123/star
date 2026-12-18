# CutFolder 模型缩略图

```cpp
struct ModelThumbnailSize { int width, height; };
struct ModelThumbnail {
    int width, height, depth;
    std::optional<Raster> image;
};
struct ModelThumbnailContext {
    CelFolderBudget* budget{};
    std::stop_token stop;
};
enum class ModelThumbnailContainer { Generic, Cel, Dga };

ModelThumbnailSize fit_model_thumbnail_size(int width, int height);
ModelThumbnail make_model_thumbnail(const Raster&, ModelThumbnailContext = {});
ModelThumbnail make_model_thumbnail(const Raster&, ModelThumbnailSize,
                                    ModelThumbnailContext = {});
Raster decode_model_thumbnail_source(std::span<const std::uint8_t>,
    std::string_view extension, ModelThumbnailContext = {});
std::optional<ModelThumbnail> decode_model_thumbnail(
    std::span<const std::uint8_t>, ModelThumbnailContext = {});
std::optional<ModelThumbnail> read_model_thumbnail(
    std::span<const std::uint8_t>, ModelThumbnailContainer,
    ModelThumbnailContext = {});
Bytes encode_model_thumbnail(const ModelThumbnail&, ModelThumbnailContext = {});
Bytes store_model_thumbnail(std::span<const std::uint8_t>,
                            const ModelThumbnail&, ModelThumbnailContext = {});
```

该后端读取模型缩略图资源，从显式 Raster 生成缩略图，并返回供显式发布的字节。输入 span 和可选 budget 仅在调用期间借用；结果拥有像素 tile 或字节存储。操作在调用线程执行，调用方同步共享 budget 和源 backing 的访问。

外层 `nullopt` 表示资源缺失或不支持。生成的 `ModelThumbnail` 可以保留零宽或零高，此时对象存在、depth32、`image` 为空；正 extent 则持有 Raster。这一区分保留极细图像的原版 fit 结果，同时避免构造非法的零尺寸 Raster。

## 资源读取

`Generic` 只在文件大于0xA08字节时检查 EOF 目录；目录首五字节必须为 `RETAS`。读取器扫描八字节 header 后的256个 LE 十字节目录项，选择首个 key0xFF07，仅检查该记录的边界和 BE key 前缀；无关坏项及后续重复 key 不影响结果。选中范围只要在完整文件内，也可与目录重叠。缺少目录/key、选中范围越过文件或记录前缀不符时返回 `nullopt`。

FF07 payload 具有18字节的 TGA 形状前缀，宽高采用原版正 signed16 域。公开 reader 把 offset16 的整个 LE word 当作 depth，包含 descriptor 字节；只有整值8、24、32获准。因此任何非零 descriptor 都返回 `nullopt`，即使通用 TGA decoder 可以接受它。Reader 忽略 image type、ID length、color map、origin 和 footer，从 offset18 开始读取 RLE。

Packet 局限于从底到顶的当前行。Repeat packet 消费一个 sample，丢弃超过行宽的重复次数；raw packet 消费声明的全部 sample，丢弃超过行宽的像素；二者均不延续到下一行。Depth24 保留 BGR，depth32 保留 BGRA。Depth8 为黑色 coverage：repeat gray 变成 `255-gray`，raw 中每个实际使用的 sample 无论数值均变成 coverage255。结果保留 depth8/24/32，DPI 为144。

`Cel` 和 `Dga` 分别要求 `CCEL`、`CDGA`，版本不大于0x01FF。读取器只检查第一个 preview section；每条记录是 BE u16 key 加 offscreen section。不匹配项按 section framing 跳过，首个 key1 交给共享 offscreen decoder，随后立即返回，保留存储的 depth、DPI 和稀疏 backing。后续坏记录、Base 和 layers 不参与读取；首个 key1 损坏时传播错误，缺少 key1 时返回 `nullopt`。CLI 不执行完整 CEL fallback。

完整图像导入将有效且受支持的 FF07 识别为辅助预览；它不提供画稿内容，也不会使文档变为未完整恢复状态。兼容图像保存会根据当前合成结果重新生成已有的有效 FF07。格式损坏或不受支持的 FF07 仍属于未恢复内容，阻止语义保存；ExactRaw 保留原始字节。重新生成得到零尺寸时不支持保存。

## Fit 与取样

Fit 采用128×96框和恢复出的 PC53、round-to-nearest 运算。每次除法和乘法均按原顺序存为 binary64；宿主舍入模式改变时拒绝。限宽分支计算 `raw_height = trunc(RN(RN(128 / width) * height))`，限高分支以96计算宽度；最终 extent 从框两侧减去同一个截断整数边距。

| 源尺寸 | 结果 |
| --- | --- |
| 16×9 | 128×72 |
| 2×2 | 96×96 |
| 128×95或127×96 | 128×96 |
| 3×2 | 128×86 |
| 7×5 | 128×92 |
| 1000×1或6272×49 | 128×0 |
| 1×1000 | 0×96 |

源 extent 为 S、正目标 extent 为 D 时，目标坐标 i 读取以下整数区间；x、y 独立应用同一规则。

```cpp
start = i * S / D;
end = std::min(S, std::max(start + 1, (i + 1) * S / D));
```

Sampler 对 B/G/R/A 分别求和，再以无符号整数除法取平均；透明像素的隐藏 RGB 参与计算。源8为黑 RGB 加 coverage byte；源24为 BGR 加 alpha255；源32为 BGRA；源64先取各 LE u16 channel 高字节，再平均。源1/2/16遵循原版 switch 的零输出。借用的稀疏源采用 `Raster::pixel` 默认值：缺失 source24 为白 RGB、强制 alpha255；缺失 source8 为零 coverage；缺失 source32/64 为白 RGB、零 alpha。这一稀疏源映射属于重建适配策略。

生成像素为 depth32、144 DPI。显式目标允许0..128乘0..96。最大 bucket area 为 `ceil(source_width/destination_width) * ceil(source_height/destination_height)`，不得超过 `UINT32_MAX/255`；取样 work 为 `max(source_width,destination_width) * max(source_height,destination_height)`。这些检查在目标分配前执行，获准域内 uint32 channel sum 不溢出。

## 编码与发布

`encode_model_thumbnail` 输出 bottom-up、descriptor0、type10 的 BGRA32 TGA payload，RLE 不跨行，并带26字节 footer。源8 coverage 展开为黑 BGRA32；源24/32/64使用共享 TGA encoder 的 channel 高字节转换。该合同建立 FF07 consumer 与像素语义兼容，不表示对原版 encoder 的普遍逐字节等同。零 extent 和其他源 depth 拒绝。

`store_model_thumbnail` 通过[共享资源 writer](../../include/retas/retas_resources.hpp)显式替换/追加 key0xFF07。Writer 先验证全部区间和重叠，再复制资源 payload，要求已有目录 canonical，并保留 retained resource 字节。发布采用其严格准入，即使原版 first-hit reader 可以接受更宽的目录域。该 helper 返回完整候选，文件系统发布由调用方负责。

```sh
paintman_process image.tga - model-thumbnail-info
paintman_process image.tga thumb.tga model-thumbnail
paintman_process image.tga image-with-thumbnail.tga model-thumbnail-store
```

三条命令均接受普通输入文件且无选项，先尝试已有 FF07 或 CEL/DGA preview。Generic 图像缺少受支持的 FF07 时，CLI 使用 core BMP/DIB、TGA、TIFF、SGI、PIC、PICT/PCT、LIF、PSD composite、RLA color 或 SKF decoder 生成。已有 FF07 不要求输入扩展名具有完整 decoder；PNG/JPEG 生成及外部 image plugin 不属于该 CLI adapter。

`model-thumbnail-info` 要求 output 为 `-`，报告 source（`ff07`、`cel-preview`、`generated`、`none`）、found，以及存在时的尺寸、depth、empty。`model-thumbnail` 导出非空缩略图。`model-thumbnail-store` 接受 generic 图像：已有有效缩略图时完整保留原文件字节，否则追加生成资源。两个文件命令都先准备完整结果，再原子替换；失败保留已有 output。只有显式把 input 也指定为 output 才会修改源文件。CEL/DGA store 及零 extent export/store 拒绝。

## 资源边界与证据

后端借用源 bytes/Raster 内存。新增分配累计核算字节数，覆盖带 padding 的256×256 tile及保守的容器/output copy预留；工作计数包括 header visit、packet 展开、取样、offscreen 解压及字节复制。可选 `CelFolderBudget` 允许关联调用共享计数；失败后计数保持已消费，表示累计准入量而非当前存活内存；空指针则每次调用采用新 ledger。CEL offscreen framing 在分配/解压前扫描并计费。取消在有界扫描/取样位置轮询，并在委托 decoder、encoder、资源 writer 返回后再次检查，随后才返回结果。

源图的宽高须为正，且符合光栅坐标与存储类型的表示范围。Sampler 在读取前检查 tile 坐标、非空所有权、精确字节长度和受支持 channel order。FF07 wire 零/负尺寸、截断 packet 和非法 offscreen framing 均有界拒绝。这些上限及严格 payload 检查属于现代安全策略。`decode_model_thumbnail_source` 接受小写且带点的扩展名，在调用 core codec 前预留源 tile、codec metadata、row buffer、inflate scratch 和 decode work。PICT 在每个源 raster、row 展开、region 和 blit 前通过 callback 准入；普通 decoder overload 保持原有行为。CLI 也把保留的输入 bytes 纳入共享 ledger。这些是保守的累计准入计数，不是 allocator overhead 或进程 RSS 的测量值。

PaintMan6.6.0.0 x86 保存的 ASM 提供 `608150`/`606D90` FF07 decode（857633–858282、859974–859992）、`607960`/`607F60` EOF 首项选择（859010–859062、859773–859919）、`43B510` CEL preview（96707–96819）及 `607A90→607310` 编码依据。`4A9770` 提供 fit、目标 depth 和144-DPI Create，常量 `dbl_9D5B50` 为144.0。rcwCmn 的 `RCRect::CalcDestRect`（119714–119890）提供 fit，`RCVOffscreen::CreateThumbnail`（176140–176762）提供整数取样和 channel switch。`paintman_model_thumbnail_contracts` 检查独立 fit/像素字面量及真实 headless CLI。

[新根 owner](cut-folder-root-contract.zh.md)和[模型路径 transport](cut-folder-model-path-contract.zh.md)保持各自合同。[已有根 loader](cut-folder-root-load-contract.zh.md)将 image 分类、thumbnail 所有权及源图自动写回接入 MN6 优先准入/load，采用显式文件系统映射和 registry extension；[持久子目录](cut-folder-children-contract.zh.md)保留 CF06 owner，[根引用 manager](cut-folder-root-manager-contract.zh.md)共享加载的根。Runtime Shell/alias provider 属于独立能力。静态证据及重建测试不建立原版运行、Windows、UI、鼠标或真实数位笔行为。
