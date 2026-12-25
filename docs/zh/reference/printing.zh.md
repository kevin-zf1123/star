# 打印画稿或律表

[English](../../reference/printing.md) · [文档索引](../README.zh.md)

在 STAR 中打开「打印」。选择「当前画稿」打印正在编辑的画稿，或选择「在主画布打开律表」打印当前选中的原画表或动画表。点击「导出 PDF…」保存页面，点击「打印…」交给系统处理。「页面设置」和「打印设置」也会打开这组设置，点击其中的「确定」只保存选项。

## 设置纸张和分页范围

选择 A4、A3、JIS B4 或美式信纸，再设置方向和以毫米为单位的整数页边距。对话框接受 0–104 mm。初始设置为 A4 纵向、页边距 10 mm、适合纸张、含摄影框，每页 48 帧、8 轨。

- 「当前画稿」把可见图层和[文字](text.zh.md)印在白底上。勾选「含摄影框」可加印可见的标准框、摄影框、安全区和标记。透光台参考、视频和选区边界不会印出。「实际尺寸」按画稿 DPI 居中排版，每英寸 72 点。例如 100 DPI 的 100 × 75 像素画稿占 72 × 54 点。如果画稿会超出纸张，请选择「适合纸张」。
- 律表按所选表中的轨道顺序打印。每段帧范围先按轨数分完页，再排下一段。例如共有 51 帧、4 轨，每页 32 帧、3 轨时，第 1、2 页排第 1–32 帧，第 3、4 页排第 33–51 帧。对白、摄影指示和音频有内容时各占一列。如果格子太小，请减少每页帧数或轨数。

[对话框](../../../src/studio/app/print_panel.cpp)在启动任务前复制画稿或律表、设置和相关标签，一次只准备一个任务。工作线程直接写出指定的 PDF，或把 [`print::Book`](../../../src/studio/app/print.hpp) 交给界面线程调起打印。界面线程通过任务的 future 获取错误。[Apple](../../../src/studio/app/print_apple.mm) 和 [Windows](../../../src/studio/app/print_windows.cpp) 适配器调用系统打印控件。[Unix 适配器](../../../src/studio/app/print_unix.cpp)打开桌面 PDF 阅读器，由用户在阅读器里选择打印机。

[`print::drawing`](../../../src/studio/app/print.cpp)开启矢量抗锯齿，每次最多渲染 256 行，处理场景背景后把剩余透明度合成到白底上。工作线程仍需容纳一整页 RGB 像素。律表按可打印区域每英寸 144 像素绘制。PDF 1.4 的每一页都嵌入一张压缩的 8 位 RGB 图像，页内文字无法单独选取。[页面测试](../../../tests/studio/print.cpp)覆盖实际尺寸、分页、指示位置和 PDF 对象偏移。

## 生成 CEL 兼容打印图像

需要按原生 CEL 打印规则合成时，调用 [`render_cel_text_print_image`](../../../include/retas/cel_text_print.hpp)。它按文档尺寸生成一张不透明的 32 位光栅图，不读取 STAR 的纸张设置或打印机选项。下面的函数在可能含文字的文档中排除框线图层。

```cpp
#include <retas/cel_text_print.hpp>
#include <array>

std::optional<retas::Raster> without_frames(const retas::DocumentData& data) {
    constexpr std::array excluded{std::uint32_t{0x40001000}};
    return retas::render_cel_text_print_image(
        data, retas::CelPrintTextFonts::Platform,
        retas::CelPrintPlaneMode::Color, excluded, {});
}
```

[渲染器](../../../src/canvas/cel_text_print.cpp)在调用期间借用文档和排除列表。图层结构为空或不受支持时返回 `std::nullopt`。已支持的结构内存在损坏数据、越界读取、超限或取消时抛出异常。页面每边须为 1–20,000 像素，分辨率须为 1–9,600 DPI。调用方的文档、缓存和撤销历史保持原样。

排除列表（`NotPrint`）按完整的 32 位图层类型码匹配，最多接受 [`capacity::count`](../../../include/retas/capacity.hpp) 项。重复项不影响结果。渲染器保留原始索引，按完整图层栈绑定 Adjust 颜色表。排除的矢量层仍需准备缓存。排除的文字层仍会解码可见文字平面，但无需字体。排除的框线层不生成绘制指令。

内容图层按逆序处理，包括隐藏的父图层。子平面的可见性仍然生效。随后按正序绘制可见框线，轮廓不透明，辅助线以 64 的 alpha 值绘制在内容后方。最后将 alpha 为零的像素设为白色，其他像素保留已合成的 RGB，整页设为不透明。可对照[排除列表](../../../tests/cel_notprint_contracts.cpp)、[Adjust](../../../tests/cel_adjust_print_contracts.cpp) 和[框线](../../../tests/cel_frame_print_contracts.cpp)用例。

## 选择 CEL 像素处理规则

默认模式为 `Color`。General 光栅使用父图层的原始 XY 偏移。DPI 相同时，父图层模式 2 强制使用完整浓度，缺失的块按白色处理。已分配的蒙版块中，值为零的位仍会跳过。[位深测试](../../../tests/cel_general_print_depth_contracts.cpp)区分了这些情形。

| General 源位深 | DPI 相同 | DPI 不同 |
| --- | --- | --- |
| 1 位 | 二值蒙版，可指定固定颜色 | 源 DPI 恰为页面的 2、4 或 8 倍时，统计每个方形采样区内置位的数量。其他比例跳过。 |
| 8 位 | 覆盖率为 `(mask * (D + 1)) >> 8`，`D` 为字节浓度 | 跳过 |
| 24 位 | 读取 BGR 和紧随其后的物理字节作为覆盖率。跨越块末尾时抛出异常。 | 跳过 |
| 32 或 64 位 | RGBA 经 Adjust 颜色表处理。父图层模式 2 优先于子平面模式 5 的白色透明规则。 | 跳过 |
| 2 或 16 位 | 跳过块内样本 | 跳过 |

矢量缓存按父图层的尺寸、DPI 和 32 或 64 位深度生成。写入页面时只应用一次位置、浓度和 Adjust。只要 DPI 不同，准备缓存后就跳过彩色像素的写入。缓存缺失时不绘制。新分配的缓存块连同边缘填充区都以透明白初始化。

| 图层类型 | 彩色内容的准备方式 | 显式选择 `LayerPalette` 模式 |
| --- | --- | --- |
| Text、Indication | 对可见的非空文字使用 `CelPrintTextFonts::Platform` 生成私有字形和引线蒙版。按未经缩放的父图层坐标加锚点定位。 | 保留彩色文字 |
| Line、Vert-Line | 使用 Common 颜色和 2 倍采样的 8 位蒙版。8 位蒙版写入 64 位缓存时会跳过，留下透明白。 | 准备后跳过写入 |
| Temp | 按 1 倍采样使用线条材质 | 保留彩色 |
| Paint、Select | 按 2 倍采样使用线条和填充材质 | 准备后跳过写入 |
| Ruler、Shape | 按 2 倍采样执行存储的绘制指令 | 准备后跳过写入 |

在 `LayerPalette` 模式下，当前 Paint、Select、Ruler 或 Shape 图层的当前平面无效，或是模式 4 的矢量平面时，渲染器会在访问缓存前报错。General 只绘制当前图层中可见、DPI 相同且为模式 4 的当前平面。渲染器将 alpha 转成不透明灰色，分别使用 `(A8 * (D + 1)) >> 8` 或以宽整数计算的 `(A16 * (257 * D + 1)) >> 24`。源读取位置在每个源块与目标块的交界处重新计算。64 位源每次前进 8 字节，1、8、24 和 32 位源每次前进 4 字节。即使浓度为零，读取也必须位于物理块内。2 和 16 位源跳过。

可分别查看 [General 调色板](../../../tests/cel_general_layp_print_contracts.cpp)、[矢量调色板](../../../tests/cel_vector_layp_print_contracts.cpp)、[Line 和 Temp](../../../tests/cel_line_layp_print_contracts.cpp)、[不同 DPI](../../../tests/cel_vector_print_dpi_default_contracts.cpp) 和[文字](../../../tests/cel_text_print_contracts.cpp)测试。
