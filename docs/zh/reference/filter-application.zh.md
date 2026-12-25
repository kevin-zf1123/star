# 应用兼容滤镜

[English](../../reference/filter-application.md) · [文档索引](../README.zh.md)

在 STAR 的图层或文件夹上添加可编辑效果，请使用[非破坏性滤镜栈](../spider-effects.zh.md)。[STAR 编辑器](../../../src/studio/app/filter_editor.cpp)预览草稿，确认时提交滤镜栈。[`retas/filters.hpp`](../../../include/retas/filters.hpp) 中的兼容接口直接写入光栅，适合处理 CEL、查看原始通道值或复现批处理结果。

| 任务 | 入口 | 谁负责撤销 |
| --- | --- | --- |
| 修改单张光栅或其中的矩形区域 | 对 `Raster&` 调用 `apply_filter` 或 `apply_filter_region` | 调用方 |
| 在文档数据副本中处理当前图层 | 对 `DocumentData&` 调用同名函数 | 调用方，可使用 `Document::transact` |
| 按文档选区和已标记平面执行滤镜 | [`Document::apply_*_filter`](../../../include/retas/document.hpp)，或组合使用 `capture_filter_preview` 和 `commit_filter_preview` | 文档，范围限于记录的区域 |
| 在图层坐标中指定工具范围和蒙版 | [`apply_filter_tool`](../../../include/retas/filter_tools.hpp) 或 `Document::apply_dust_tool` | 数据函数由调用方负责，除尘方法由文档负责 |
| 按配方处理文件 | `paintman_process` 的 `batch-current` 命令 | 将结果另存为新文件 |

参数、适用位深和数值示例见[颜色与查找表](filter-color.zh.md)、[模糊与锐化](filter-kernels.zh.md)和[除尘](filter-dust.zh.md)。

## 给 CEL 应用柔和模糊

从仓库根目录运行，使用支持 BatchSet 的构建。以下示例创建只有一个处理步骤的配方，处理样例画稿，再将结果渲染到新目录。创建配方命令末尾的 `-` 表示对第 7 号操作使用默认参数。

```sh
process=build/core/paintman_process
src=tests/fixtures/brush_b_guard_repair.cel
out=$(mktemp -d)
"$process" - "$out/recipe" batch-set-prefs --batch-input "$src" --batch-output "$out" --name Blur --batch-item 7 -
"$process" "$out/recipe" "$out/soft.cel" batch-current --document "$src"
"$process" "$out/soft.cel" "$out/soft.png" render
printf '%s\n' "$out/soft.png"
```

配方含输入、处理和输出三项。这个样例的 `batch-current` 应返回 `items=1` 和 `native_status=1219`。命令完成但状态为 1 时，配方可能跳过了图层。请检查图层族以及操作参数中对应的 `select` 和 `check` 标志。状态 2 表示执行中止，命令返回失败。

| 批处理编号 | 操作 |
| --- | --- |
| 3、4、5、6 | Contrast、AutoContrast、ToneCurve、Level |
| 7、8、9、10 | BlurSoft、BlurHard、SharpSoft、SharpHard |
| 11 | Invert，仅批处理可用 |
| 15、16、17、18、21 | UnsharpMask、GaussianBlur、Hsv、ColorBalance、Dust |

这些编号来自[批处理工厂](../../../src/workflow/batch_operation.cpp)。将最后一个 `-` 换成对应操作的 PFF，就能指定参数和目标图层族。批处理逐个处理匹配的图层，跳过普通命令对标记的检查。编号 3、5、6 开启 `make_adjust` 后跳过逐层匹配。最上方是调整层时追加一个平面，否则在顶部新建调整层。此时返回状态 1，仍会记一条结构撤销记录。[命令行](../../../src/cli/batch_workflow.cpp)也支持文件列表和序列。运行文件列表前请检查输出位置，配方有可能覆盖输入文件。

## 处理矩形区域，不记录撤销

下面的 C++23 示例链接 `retas_core`，只调暗第一个像素。`Rect` 依次保存 x、y、宽、高，右边和下边不包含在区域内。

```cpp
#include "retas/filters.hpp"

int main() {
    using namespace retas;
    Raster image(2, 1, 32, 144);
    image.set_pixel(0, 0, Pixel::rgba8(60, 80, 100));
    image.set_pixel(1, 0, Pixel::rgba8(60, 80, 100));
    const auto result = apply_filter_region(image, FilterKind::Contrast,
        ContrastSettings{0, -20}, Rect{0, 0, 1, 1});
    return result.modified() && result.changed_pixels == 1 &&
           image.pixel(0, 0) == Pixel::rgba8(40, 60, 80) &&
           image.pixel(1, 0) == Pixel::rgba8(60, 80, 100) ? 0 : 1;
}
```

[区域处理函数](../../../src/filters/filters.cpp)读取原图，在私有副本中准备结果。`Raster` 的矩形和蒙版都用局部坐标。`DocumentData` 的矩形用文档坐标，蒙版用图层局部坐标。函数只减一次图层原点。传入矩形或蒙版时，每个目标的文档、图层、平面和光栅 DPI 都要相同。任何目标遭拒或取消，整批候选修改都会丢弃。

对支持的图层，`DocumentData` 通常遍历可见光栅平面。当前平面为不透明度模式 4 时，只选择该平面。高斯模糊只处理可见图层中可见的当前平面。在主要执行图层族中，如果当前平面为模式 4，自动对比度和除尘会拒绝请求。此接口的固定卷积预设还支持图层族 `0x14002000`。

用 `FilterResult::modified()` 判断是否提交数据修改。它检查状态是否为 `Applied`。新建透明图块或只修改填充字节时，变化像素数可能为零。除尘即使存储完全相同，也可能报告扫描完成。`Unchanged` 保留输入原状。分别检查 `cancelled()` 和 `rejected()`，拒绝时读取 `error`。

## 准备并提交文档修改

使用 `make_document` 新建文档后，先给图层和平面都设置 `common.flags[2] = 1`。普通修改可直接调用 `doc.apply_contrast_filter({0, -20})` 等方法。希望在同一原图上试多组参数时，捕获一次，再为每组参数调用 `run`。下面的函数要求文档目标符合执行条件，浮动内容已经结算。捕获可能抛出异常，调用方需要处理。

```cpp
#include "retas/filters.hpp"

retas::FilterDriverResult darken(retas::Document& doc, std::stop_token stop) {
    using namespace retas;
    auto preview = doc.capture_filter_preview(FilterKind::Contrast, stop);
    auto result = preview.run(ContrastSettings{0, -20}, true, stop);
    if (!preview.ready())
        return result;
    return doc.commit_filter_preview(preview, stop, "Darken");
}
```

[捕获对象](../../../src/document/document.cpp)持有画稿和选区的深副本。原文档须保持存活。所有预览副本的调用都要串行执行。若交给工作线程计算，应先等待线程结束，再检查 `ready()` 或提交。每次获准运行都会从原始快照开始，替换上次候选结果。计算取消或遭拒后，预览不再就绪。放弃预览会保留当前文档原状。

提交方准备好存储后，再次核对原文档、画稿、平面身份、选区、状态代次和历史。成功提交会同时消耗所有副本的提交资格。提交时取消或分配失败，已就绪的候选结果仍可重试。源数据变化后要重新捕获。输入非法、访问越过图块、算术溢出或超出工作量与存储限额时，私有修改都会丢弃。`FilterPreview::resources()` 返回该次操作累计的存储和工作量，提交后包括历史开销。

### 选择平面

[文档驱动](../../../src/filters/filter_document.cpp)分别判断命令是否可用和光栅是否能执行。对光栅图层，`can_apply_document_filter` 要求图层已解码且可见，当前平面有效，并且至少有一个已标记、可见、可操作的平面。捕获前用 `document_filter_executes_on_layer` 检查滤镜种类和图层族。

| 图层族 | 普通光栅执行 |
| --- | --- |
| `0x10000100`、`0x11000800`、`0x11001000`、`0x18004000` | 全部 13 种普通滤镜 |
| `0x10000400` | 查询可接受普通滤镜，只有除尘实际处理光栅 |
| `0x10008000`、`0x12000200`、`0x14002000` | 仅除尘，当前平面为模式 4 也可用 |
| `0x40000200` | 对比度、色阶、色调曲线的直接方法使用独立的[调整图层路径](adjustments.zh.md) |

表中前两行的图层族在当前平面为模式 4 时，查询会排除除尘和自动对比度。若当前平面为其他模式，已标记的模式 4 兄弟平面仍可执行。执行时图层须已标记、可见且可操作。若当前平面为模式 4 且可见，即便未标记也单独处理。其他模式按存储顺序遍历已标记的可见平面。查询通过后，遍历不再逐个检查平面是否忙碌或可操作。

所有纳入历史或实际处理的光栅都要与平面的宽、高、位深相同。DPI 须为正且有限。除尘还要求平面与光栅的 DPI 相同。含填充区在内，每个物理图块为 256 × 256 个样本。规范色序在 1、2、8、16 位时为 0，RGB24 为 4，RGBA32/64 为 3。补齐缺块时，低于 RGB24 的深度初始化为零，RGB24 为白色 BGR，RGBA 为透明白。

### 映射文档选区

[选区状态](../../../include/retas/selection.hpp)由文档持有。用已保存的参数重复执行时，需要重新捕获当前选区。颜色滤镜、反遮罩锐化和固定卷积的[逐点判断](../../../src/filters/filter_table_selection.hpp)在 `Cleared`（0）和 `FullPlane`（1）时覆盖整张光栅。其余状态在每个坐标轴上按下式计算。这里的 DPI 来自图层与平面的 Common 记录。

```text
delta = selection.origin - layer.origin
R = intersect(selection.bounds + delta, raster page)
q = trunc0(pixel * (layerDPI / planeDPI))
```

`Rectangle`（2）要求 q 位于 R 内。`Mask`（3）和 `VectorIndicated`（4）还要求原始蒙版在 `q - delta` 处的位为 1。平面原点、光栅 DPI 和蒙版 DPI 不参与额外变换。图层为 100 dpi、平面为 200 dpi、偏移为零时，x 范围 [1, 2) 选中第 2、3 列，列号从零开始。先把未缩放的矩形与光栅求交，再逐点判断。空交集和交集非空但蒙版全零会触发不同的处理。

选区限制输出中心。卷积可读取选区外的邻点，自动对比度统计整张源图。[高斯模糊](filter-kernels.zh.md)从选区载体推导页面边界。[除尘](filter-dust.zh.md)按平面映射各边，在选择邻色前清除分量中被排除的点。

### 解读状态与撤销

| 普通执行结果 | 提交到文档的内容 |
| --- | --- |
| `Applied`（1219） | 新增一条历史并清空重做，即便像素相同或没有记录任何区域 |
| `Skipped`（1） | 保留准备历史时设置的脏标志，保留撤销和重做 |
| `WorkerFailed`（2） | 在该平面停止。保留先前完成的写入和已设置的脏标志，不新增历史 |
| `Cancelled`（0）或 `Rejected`（-1） | 画稿和历史均不接收候选修改 |

**普通执行**先准备历史。状态 0 绑定每个平面的整页。状态 1–4 将存储的选区矩形平移 `delta`，四边分别乘 `plane0DPI / layerDPI`，向零截断后裁到第 0 个平面。若交集为空，跳过所有绑定。否则，每个平面都将这个公共窗口裁到自己的页面后绑定，包括隐藏平面和单独求交后为空的平面。

**缓存执行**（默认的 `run(settings, true)`）到提交时才准备历史。各光栅平面按自己的 DPI 映射窗口，跳过空窗口。已就绪的 `Skipped` 或 `WorkerFailed` 候选会按 `Applied` 提交，包括已完成的写入。传入 `false` 则沿用普通执行的状态和历史规则。

[撤销和重做](../../../src/document/raster_history.hpp)按捕获的平面身份定位，只复制绑定范围。撤销时才为重做保存反向区域。之后改变的选区、标记和可见性都会保留。记录范围外的写入或图块分配可能在撤销后继续存在。绑定或回放会置位 `raster_modified`，保存时清除。历史为空项时，可能已有未绑定的修改而文档仍显示干净。请分别检查 `status`、`storage_changed` 和 `changed_pixels`。

准确覆盖整页的历史复制会替换图块集合，并包含填充字节。局部复制保留原始编码和隐藏色。深度为 1、2、8、32 时，完整的 256 × 256 块逐字节复制，源块缺失则删除目标块。其他缺失样本写入对应深度的初始值。深度为 1、2、32 时，复制不足整块宽度的区域，可能在末行下方分配图块。64 位的缺失源块可能使右侧下一块被分配。额外分配都在目标页内。[按规范保存 CEL/DGA](../../../src/canvas/raster/raster.cpp) 时，另行移除覆盖率全零、完全透明或 RGB24 全黑的图块。

可查阅[选区测试](../../../tests/filter_selection_contracts.cpp)、[预览测试](../../../tests/filter_dust_preview_contracts.cpp)、[历史测试](../../../tests/filter_dust_history_contracts.cpp)和[批处理命令行测试](../../../tests/batch_workflow_cli_contracts.cpp)。
