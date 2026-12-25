# 打开、保存与恢复 CEL 和 DGA 画稿

[English](../../reference/file-io.md) · [文档索引](../README.zh.md)

在 STAR 中保存工程，可以保留画稿与工程的关联，便于继续编辑。要查看独立 CEL 或 DGA 的图层、原样复制或重新保存原生文件，可用 `paintman_inspect`。合成单张图像见[图像输出](image-output.zh.md)，SXF 和 TSF 文件见[律表](exposure-sheets.zh.md)。

## 查看画稿并核对副本

构建 `paintman_inspect` 后，在仓库根目录运行以下命令。输出写入新建的临时目录。

```sh
out=$(mktemp -d)
src=tests/fixtures/brush_b_guard_repair.cel
build/core/paintman_inspect "$src" --exact "$out/copy.cel"
cmp "$src" "$out/copy.cel"
build/core/paintman_inspect "$src" --canonical "$out/saved.cel"
build/core/paintman_inspect "$out/saved.cel"
```

[示例文件](../../../tests/fixtures/brush_b_guard_repair.cel)为 2340 × 1654，只有一个 32 位光栅平面，分配了两个图块。文件相同时 `cmp` 没有输出。[检查工具](../../../src/cli/inspect.cpp)在写入前打印**输入文件**的 JSON。请检查退出状态，并单独读取输出文件。读取、解码或写入失败返回 1，参数用法错误返回 2。

`--exact` 解码后复制原始字节。`--canonical` 按输入文件的类型重新编码，即使目标后缀不同也沿用原类型。转换格式请用 `Document::save`，它遇到 `.dga` 后缀时写 DGA，忽略大小写，其他后缀写 CEL。

## 通过库保存

下面的 C++23 函数使用[文档接口](../../../include/retas/document.hpp)。新建画稿时用第一个。需要逐字节保留未修改的原文件时用第二个。

```cpp
#include <retas/document.hpp>

void new_drawing(const std::filesystem::path& path) {
    retas::Document doc(retas::make_document(1280, 960, 32, 144));
    doc.save(path, retas::SavePolicy::LegacyCanonical, 6);
}

bool copy_original(retas::Document& doc, const std::filesystem::path& path) {
    if (!doc.can_save_exact())
        return false;
    doc.save(path, retas::SavePolicy::ExactRaw);
    return true;
}
```

`can_save_exact()` 会比对当前内容和已保存快照，并检查正在进行的编辑操作。只看未修改标记不足以判断能否原样复制。仅存放在容器中的页面没有独立原文件。`ExactRaw` 忽略压缩与预览选项，保留文档原路径和快照，存在浮动选区时拒绝写入。调用方需处理 I/O 异常。

[普通保存](../../../src/document/document.cpp)先验证压缩级别并落定浮动内容，再创建独立快照。程序清理快照中的空图块，准备文件字节和独立的保存基准，替换目标前再次核对文档版本、路径和内容。替换成功后才把整理过的图块装入当前文档，并标记为已保存。

失败时原文件保留，整理过的快照不会替换当前内容。此时浮动内容可能已经落定。保存期间应串行安排文档及共享图块的修改。后台保存完成时若已有更新的编辑，`accept_saved_snapshot` 返回 false，更新文件关联，同时保留较新的画稿和未保存标记。详见[历史与快照测试](../../../tests/document_history_contracts.cpp)。

## 读取原生文件布局

[CEL 编解码器](../../../src/io/cel/native_cel.cpp)使用[大端归档字段](../../../include/retas/archive.hpp)。每个分段以 `u32` 字节数开头，长度不含计数字段本身。`FormatError` 会给出读取失败处的偏移。

| 文件顺序 | 保存内容 |
| --- | --- |
| 文件头 | `CCEL` 或 `CDGA`，随后为 `u16` 版本号。普通保存写 `0x0100`，读取时版本高字节大于 1 会报错。 |
| 预览段 | 每幅光栅前有一个 `u16` 键。键 1 适配 128 × 96，键 2 适配 64 × 48。CEL 另有适配 160 × 120 的键 4。 |
| 基本信息段 | 画布尺寸、分辨率、画框几何与其余 `BaseInfo` 字段 |
| 图层段 | `i32` 数量、`i32` 当前图层，随后每层一个 `u32` 类型和一个分段。读取器保留本段剩余字节。 |
| 尾部 | 保留的尾部数据和可选的 STAR 效果。跳过效果的读取器看到的是应用效果前的画稿。 |

启用 `NativePreviewOptions::v5_compatible` 后，在最前面加上键 8 的全尺寸高质量预览。无法生成该预览时会报错。普通保存遇到不支持的内容时可能保留原预览。最小线宽设置未知时，`match_dga_preview` 会尝试重现已保存的预览像素，无匹配时返回 `nullopt`。参见[预览尺寸测试](../../../tests/native_cel_interop_contracts.cpp)。

压缩级别接受 -1 到 9。零写入未压缩图块，-1 使用 zlib 默认值。显式指定级别会使已解析的 CEL 光栅重新编码。省略时，未变的 CEL 分段可保留原字节。DGA 的光栅平面始终使用 -1，预览使用指定级别。重写平面时保留该类型的扩展数据和尾部字节。

## 判断图块数变化的原因

[`Raster::optimize_storage`](../../../src/canvas/raster/raster.cpp) 先验证全部图块，再逐个决定是否删除。每个已分配的 256 × 256 图块只检查图像范围内的像素。只要有一个样本符合保留条件，整块都保留，包括隐藏颜色和填充字节。Stylos 一位线稿平面的宽高各可达页面的八倍，每块解压后占 8192 字节。清理时无需分配缺失图块。

| 位深 | 至少一个样本满足以下条件时保留图块 |
| --- | --- |
| 1 或 8 | 位或字节非零 |
| 2 | 完整图块要求 `byte & 0xAA` 非零，即编码 2 或 3。边缘不完整的图块还保留编码 1。 |
| 16 | 偏移 0 的透明度非零 |
| 24 | B、G、R 任一字节非零 |
| 32 | 偏移 3 的透明度非零 |
| 64 | 偏移 6–7 的小端透明度非零 |

例如，24 位全黑图块会消失，全白图块则保留。32 位图块若完全透明，仅有隐藏 RGB 无法保留它。24 位的颜色顺序不为 4，或 32/64 位的颜色顺序不为 3 时，清理会跳过该光栅。[存储测试](../../../tests/native_storage_contracts.cpp)涵盖边缘图块、写入失败、独立保存基准和 DGA 压缩。

## 恢复已保存的像素或重试保存

STAR 的[恢复操作](../../../src/studio/app/paper_actions.cpp)读取画稿关联的已保存快照。恢复整张画稿会清除选区。恢复单层时按运行时标识匹配图层。有选区时只恢复选中的光栅区域。图层含有笔墨数据时，请先取消选区再恢复整层。

库调用方在加载后用 `saved_raster_bindings(data, false)` 记录文件标识，普通保存后传 `true` 记录从 1 开始的编号。[`revert_raster_selection`](../../../src/workflow/file_workflow.cpp) 要求文档已修改、有活动选区，且选中的光栅图层可见并未锁定。请先结束浮动编辑、画框移动和消失点移动。标识缺失或没有交叠时跳过。重复标识、匹配图层类型不合或无效掩码会中止整个副本的修改。恢复成功后保留选区，即使像素相同也新增一次撤销记录。

分辨率不同时，原点取自图层。每个平面按平面 DPI 除以图层 DPI 分别缩放矩形各边并截断。掩码独立按光栅 DPI 除以页面 DPI 的整数部分放大，比值小于一时跳过该次掩码处理。复制按像素偏移进行，不再次缩放。32 位和 64 位目标按字节精度混合，更低位深按像素类型转换。

STAR 提示[保存出错](../../../src/studio/app/save_problem.cpp)时，请核对显示的目标文件。恢复访问权限后重试，或另存以保留两份内容。替换程序识别出的工程目标需要确认。在 iPad 上授权访问文件夹时，须选择该文件的父目录。

无界面程序可用 [`CloseSavePolicy`](../../../include/retas/file_workflow.hpp)。文档未修改或仍有其他视图时可直接关闭。最后一个视图有修改时，只有该类型启用了自动保存且路径可用才会直接保存，否则询问用户。`prepare_score_close` 写入 SXF，在取消、答复已失效或未命名的保存请求下返回 false，并将写入异常传给调用方。
