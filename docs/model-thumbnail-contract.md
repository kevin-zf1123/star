# CutFolder model thumbnails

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

The backend reads model-thumbnail resources, generates a thumbnail from an explicit Raster, and returns bytes for explicit publication. Input spans and the optional budget are borrowed for the duration of a call. Results own their pixel tiles or byte storage. Calls execute on the caller's thread; callers synchronize access to a shared budget and source backing.

An outer `nullopt` means that a resource is absent or unsupported. A generated `ModelThumbnail` with zero width or height is present, has depth32, and has an empty `image`. A positive extent has an owned Raster. This distinction preserves the native fit result for very thin images without constructing an invalid zero-sized Raster.

## Reading resources

For `Generic`, the reader checks the EOF directory only when the file is larger than0xA08 bytes. The first five directory bytes must spell `RETAS`. It scans the256 little-endian ten-byte entries after the eight-byte header and selects the first key0xFF07. Only that record's bounds and big-endian key prefix are checked; unrelated malformed entries and later duplicate keys have no effect. The selected range may overlap the directory if it is contained in the complete file. A missing directory/key, out-of-file selected range or incorrect record prefix returns `nullopt`.

The FF07 payload has an18-byte TGA-shaped prefix. Width and height use the native positive signed16-bit domain. The public reader passes the entire little-endian word at offset16 as depth, including the descriptor byte. Only the combined values8,24,32 are accepted. Every nonzero descriptor therefore returns `nullopt`, even when a general TGA decoder would accept it. The reader ignores image type, ID length, color map fields, origin and footer, and begins RLE packets at offset18.

Packets are local to each bottom-up row. A repeated packet consumes one sample and discards repetitions beyond the current row. A raw packet consumes all declared samples and discards samples beyond that row. Neither packet carries into the next row. Depth24 preserves BGR and depth32 preserves BGRA. Depth8 produces black coverage: a repeated gray sample becomes `255-gray`; every used raw sample becomes coverage255 regardless of its value. The result retains depth8/24/32 and uses144 DPI.

For `Cel` and `Dga`, the reader requires `CCEL` and `CDGA` respectively, followed by a version at most0x01FF. It examines only the first preview section. Each record has a big-endian u16 key followed by an offscreen section. Nonmatching records are skipped by section framing; the first key1 is expanded with the shared offscreen decoder. Reading returns immediately, preserving the offscreen's stored depth, DPI and sparse backing. Invalid later records, Base and layers are outside this read. A malformed first key1 propagates its error; a missing key1 returns `nullopt`. The CLI performs no full-CEL fallback.

Full-image import validates a supported FF07 as an auxiliary preview; it contributes no artwork and does not mark the document incomplete. Compatible image saving regenerates an existing valid FF07 from the current composite. Malformed or unsupported FF07 remains unrestored content and blocks semantic saving; ExactRaw retains its original bytes. A zero-extent regeneration is unsupported.

## Fit and sampling

Fit uses a128×96 box and the recovered PC53, round-to-nearest arithmetic. Each division and multiplication is stored as binary64 in the original operation order. A changed host rounding mode rejects. A width-bound image computes `raw_height = trunc(RN(RN(128 / width) * height))`; a height-bound image computes the corresponding width using96. Each final extent subtracts the same truncated integer margin from both sides of the box.

| Source | Result |
| --- | --- |
| 16×9 | 128×72 |
| 2×2 | 96×96 |
| 128×95 or127×96 | 128×96 |
| 3×2 | 128×86 |
| 7×5 | 128×92 |
| 1000×1 or6272×49 | 128×0 |
| 1×1000 | 0×96 |

For source extent S and positive destination extent D, destination coordinate i samples the integer interval below. The same rule applies independently to x and y.

```cpp
start = i * S / D;
end = std::min(S, std::max(start + 1, (i + 1) * S / D));
```

The sampler averages B, G, R and A independently with unsigned integer division. Transparent pixels contribute their hidden RGB. Source8 contributes black RGB and its coverage byte; source24 contributes BGR and alpha255; source32 contributes BGRA; source64 takes each little-endian u16 channel's high byte before averaging. Source1/2/16 follows the native switch's zero output. Borrowed sparse sources use `Raster::pixel` defaults: missing source24 pixels are white with forced alpha255; missing source8 pixels have zero coverage; missing source32/64 pixels have white RGB and zero alpha. This sparse-source mapping is a rebuild adapter rule.

Generated pixels use depth32 and144 DPI. Explicit destinations admit0..128 by0..96. The maximum bucket area is `ceil(source_width/destination_width) * ceil(source_height/destination_height)` and must be at most `UINT32_MAX/255`. Sampling work is `max(source_width,destination_width) * max(source_height,destination_height)`. These bounds are checked before destination allocation; channel sums use uint32 without overflow in the admitted domain.

## Encoding and publication

`encode_model_thumbnail` emits a bottom-up, descriptor0, type10 BGRA32 TGA payload with row-local RLE and the26-byte footer. Source8 coverage expands to black BGRA32; source24/32/64 uses the shared TGA encoder's high-byte channel conversion. This establishes compatibility with the FF07 consumer and pixel semantics, rather than general byte-for-byte equivalence to the native encoder. Zero extents and other source depths reject.

`store_model_thumbnail` explicitly replaces/appends key0xFF07 through the [shared resource writer](../include/retas/retas_resources.hpp). That writer validates all ranges and overlaps before copying any resource payload, requires canonical existing directories and preserves retained resource bytes. Its strict admission applies to publication even though the native first-hit reader accepts a wider set of directories. This helper returns a complete candidate; callers own filesystem publication.

```sh
paintman_process image.tga - model-thumbnail-info
paintman_process image.tga thumb.tga model-thumbnail
paintman_process image.tga image-with-thumbnail.tga model-thumbnail-store
```

All three operations accept regular input files and no options. They first try the existing FF07 or CEL/DGA preview. When a generic image has no supported FF07, the CLI generates through its core BMP/DIB, TGA, TIFF, SGI, PIC, PICT/PCT, LIF, PSD composite, RLA color or SKF decoder. An existing FF07 can be read even when the input's extension has no full decoder. PNG/JPEG generation and external image plugins are outside this CLI adapter.

`model-thumbnail-info` requires output `-` and reports source (`ff07`, `cel-preview`, `generated` or `none`), found state and, when present, dimensions, depth and empty state. `model-thumbnail` exports a nonempty thumbnail. `model-thumbnail-store` accepts generic images, retains the complete original bytes when a valid thumbnail already exists, and otherwise appends the generated resource. Both file operations prepare the complete result before atomic replacement; a failed operation leaves an existing output intact. The input is changed only when it is explicitly selected as output. CEL/DGA store and zero-extent export/store reject.

## Resource bounds and evidence

The backend borrows source bytes/Raster memory. Allocation uses cumulative byte counters, including padded256×256 tiles and conservative container/output-copy allowances. Work counters cover header visits, packet expansion, sampling, offscreen decompression and byte copying. The optional `CelFolderBudget` lets a caller share these counters across related calls; counters remain consumed after failure and represent cumulative admission rather than current live memory. A null budget selects a fresh ledger for that call. CEL offscreen framing is scanned and charged before allocation/decompression. Cancellation is polled at bounded scan/sample boundaries and after delegated decoder, encoder and resource-writer calls before returning their results.

Source dimensions must be positive and fit the raster coordinate and storage types. The sampler checks tile bounds, ownership, exact tile sizes and supported channel orders before pixel access. FF07 wire zero/negative dimensions, truncated packets and invalid offscreen framing reject with bounded errors. These limits and strict payload checks are modern safety policies. `decode_model_thumbnail_source` accepts lower-case dotted extensions and reserves source tiles, codec metadata, row buffers, inflate scratch and decode work before invoking the core codec. PICT uses admission callbacks before each source raster, row expansion, region and blit; its ordinary decoder overload retains the same behavior. The CLI also counts its retained input bytes in the shared ledger. These are conservative cumulative admission counters rather than measurements of allocator overhead or process RSS.

PaintMan6.6.0.0 x86 saved ASM establishes `608150`/`606D90` FF07 decoding (857633–858282,859974–859992), `607960`/`607F60` EOF first-hit selection (859010–859062,859773–859919), `43B510` CEL preview (96707–96819), and `607A90→607310` encoding. `4A9770` supplies fit, destination depth and144-DPI creation; constant `dbl_9D5B50` is144.0. Saved rcwCmn `RCRect::CalcDestRect` (119714–119890) supplies fitting, and `RCVOffscreen::CreateThumbnail` (176140–176762) supplies integer sampling and channel switches. Independent fit/pixel literals and the actual headless CLI are exercised by `paintman_model_thumbnail_contracts`.

The [new-root owner](cut-folder-root-contract.md) and [model path transport](cut-folder-model-path-contract.md) retain their own contracts. The [existing-root loader](cut-folder-root-load-contract.md) connects image classification, thumbnail ownership and automatic source writeback to MN6-priority admission/load. It uses explicit filesystem mappings and registry extensions; [persistent children](cut-folder-children-contract.md) retain CF06 owners and the [root reference manager](cut-folder-root-manager-contract.md) shares loaded roots. Runtime Shell/alias providers are separate capabilities. Static evidence and rebuilt tests do not establish original execution, Windows, UI, mouse or physical-pen behavior.
