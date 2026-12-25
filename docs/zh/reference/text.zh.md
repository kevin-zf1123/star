# 编辑和渲染文字

[English](../../reference/text.md) · [文档索引](../README.zh.md)

在 STAR 中打开可编辑的画稿，选择「文字」工具，轻点画布定位，再输入文字、字体、字号和位置。需要自动换行时，把拖动动作设为创建文本框，横向和纵向都至少拖动两个画稿像素。对话框会填入左上角坐标和拖动范围的宽高。某一边填 0 表示自动计算该边尺寸。

## 选择保存内容

| [文字对话框](../../../src/studio/app/paper_actions.cpp)中的选项 | 结果 |
| --- | --- |
| 「可编辑文字图层」 | 创建文字层（`0x40000800`），其中包含可编辑的文字平面（`0x40000004`）。 |
| 「指示文字」 | 创建指示文字层（`0x48040800`），其中包含同一类型的文字平面。[完稿输出](../../../src/studio/app/finish_artwork.cpp)需要同时包含文字和指示才能显示它。 |
| 「写入当前光栅平面」 | 把像素写进当前光栅。撤销可恢复原像素。重新打开写入后的图像时，无法从像素还原可编辑文字。 |

要在同一层放置多段文字，请选择向当前层添加的插入方式。当前层可见、未锁定、已解码且与所选类型一致时，STAR 会追加一个平面。其他情况会新建图层。对话框不接受空文字，提交时还会确认画稿与打开对话框时一致。

点击属性面板的[「编辑本层文字」](../../../src/studio/app/inspector.cpp)可重新编辑当前文字。使用「文字」工具的默认选择方式时，单击已有文本框即可编辑。使用「对象」工具并启用文字目标时，双击即可编辑。要同时移动多段文字，先选用框选动作圈住多个文本框，再切换到移动文字，在选中区域内拖动。[文本框编辑器](../../../src/studio/app/lettering_tool.cpp)把这次移动合成一步撤销。缩放时会同步调整文本框、字号和字形宽高百分比。拖动缩放手柄时，Shift 可临时反转保持比例的选项。

例如，创建 249 × 220 像素的文本框，选用 19.5 点竖排，输入「描画45試作」，注音填「びょうが」。保存为 CEL 后重开文本框，仍可编辑注音、文本框尺寸和小数字号。[工作台测试](../../../tests/studio/workbench.cpp)用该例检查渲染、重开、撤销和多框移动。

## 排版和光栅化

[STAR 渲染器](../../../src/studio/render/lettering.cpp)用页面 DPI 除以平面 DPI，把局部锚点和尺寸换算成页面像素。文字锚点取整，平面未指定的边长采用对应的页面尺寸。原生文字若启用了引线，就从锚点画到引线端点，超出光栅的部分裁掉。图层位置单独应用。

- [文本框排版](../../../src/studio/render/text_layout.cpp)在对话框中接受 0.1–2,048 点。渲染器将 `points * page_dpi / 72` 四舍五入，最小取 1 像素，超过 4,096 像素时报错。例如 144 DPI 下的 19.5 点对应 39 像素。横排且没有换行、字距调整或压缩时，按连续文本段进行字形塑形。其他排版会把常见组合符号与相连字符归入同一字簇。竖排时各列从右向左推进，短数字串可以保持横排。
- 横排的注音放在文字上方，竖排的注音放在文字右侧。渲染器在局部坐标中生成覆盖率，以文本框中心为基准依次应用翻转、水平错切、垂直错切和旋转，再按背景、边缘、文字的顺序采样。硬边模式以 128 为阈值，其他设置使用双线性采样。覆盖图和去重后的字形图像总量各自最多容纳 33,554,432 个像素。
- [圆弧文字](../../../include/retas/drawing_effects.hpp)以锚点为圆心。半径范围为 1–65,535 像素，起始角从正上方算起，范围为 0–359 度，扫过角度为 1–360 度。只沿弧线排第一行，下一个字簇放不下时停止。均匀分布会把剩余弧长分给字间空隙，整圆还包括首尾之间的空隙。使用[圆弧控制点](../../../src/studio/app/arc_tool.cpp)可调整圆形。
- [字形塑形](../../../src/studio/render/text_shape.cpp)在 Apple 平台使用 Core Text 处理带样式的文本段，可控制连字、上下文替代、字偶距和标点。其他平台调用 spiderUI，再在蒙版上合成粗体和斜体。安装的字体和平台字体替代会影响测量结果与像素。

「写入当前光栅平面」要求目标是可见、未锁定、与页面 DPI 相同且没有附加墨迹数据的 32 或 64 位 BGRA 光栅。STAR 绘制前会把锚点减去图层偏移。[写入函数](../../../src/tools/raster/raster_stroke_pixels.cpp)将覆盖率非零的样本写为完全不透明。32 或 64 位目标处于不透明度模式 4 时，保留目标 RGB，用源图的 8 位通道计算灰度 `(4897*R + 9611*G + 1876*B) >> 14`，扩展到目标位深后替换 alpha。未覆盖的像素保持原样。底层函数还接受标准布局的 1、2、8、16 和 24 位目标，默认写黑色，仅写 alpha 时会清除 8 位及以下目标的覆盖。

## 读取保存的文字平面

用 [`retas/text_tool.hpp`](../../../include/retas/text_tool.hpp) 中的[编解码函数](../../../src/tools/text_tool.cpp)替换文字，保留字体、位置、颜色和尾部数据。

```cpp
#include <retas/text_tool.hpp>

retas::Bytes label_shot(std::span<const std::uint8_t> plane_payload) {
    auto settings = retas::decode_text_parameters(plane_payload);
    settings.text = retas::ascii("A-07");
    return retas::encode_text_parameters(settings);
}
```

[归档格式](../../../include/retas/archive.hpp)使用大端整数。平面的 `specific` 数据先写文字和字体名，每项以 16 位字节数开头。随后依次写入八个 32 位字段，分别是整数字号、文字和引线的 COLORREF 颜色、有符号引线开关、文字 X/Y 和引线 X/Y。颜色从最低字节起依次为红、绿、蓝。编解码器保留颜色高字节、开关原值和尾部字节。STAR 使用工程编码写入编辑结果。读取 UTF-8 工程时，如果解码失败，会再尝试 CP936。

[`lettering::set_layout`](../../../src/studio/render/text_layout.cpp)只替换尾部最后一个 STAR 数据包，保留其他尾部字节。它先写入包含 `size`、`type` 和 `reading` 的 MessagePack 数据，再写入大端 32 位数据长度、ASCII 字符串 `STARTXT` 和字节 1。默认排版会移除该数据包。数据上限为 256 KiB，宽高各为 0–1,000,000，注音最多 65,535 字节且不能内含 NUL。整数字号四舍五入后至少为 1。小数字号按同一规则取整后与整数字段一致时，排版器采用小数值。[圆弧设置](../../../src/io/cel/layer_style.cpp)随平面保存在图层样式记录中。

[`Document::set_text_layout`](../../../src/document/document.cpp)为撤销记录图层和平面标识、原数据、名称及圆弧参数。派生光栅保存在 `Plane::runtime_text_cache` 中。查找缓存时检查数据、源尺寸、DPI 和圆弧。STAR 在载入时重新生成缺失缓存。单个平面渲染失败会清空该缓存，内存分配异常则向上传递。[`worker_copy`](../../../src/studio/render/lettering.cpp)在私有显示副本中将文字换成光栅平面，无法取得像素时报 `type.unreadable`。可编辑文档保留文字参数。

## 在 STAR 外渲染普通 CEL 文字

对于包含普通文字或指示文字平面的 CEL，可在[命令行渲染器](../../../src/cli/process.cpp)中显式指定系统字体。将 `paintman_process` 放在命令搜索路径中，并在当前目录准备 `input.cel`，以下两条命令分别输出每通道 8 位和 16 位的 PNG 文件。

```sh
paintman_process input.cel text.png render --text-font-backend system
paintman_process input.cel text16.png render --png16 --text-font-backend system
```

[构建选项](../../../cmake/Backends.cmake) `STAR_PLATFORM_TEXT` 依赖 spiderUI，首次配置时默认取 `RETAS_BUILD_STUDIO` 的值。构造 [`TextFontBackend`](../../../include/retas/text_font_backend.hpp) 前可调用 `retas::text_font_backend_available()`。未启用此功能时，构造函数会抛出异常。该适配器读取原生字段，按 CP936 字符串规则处理文字。需要上文中的文本框样式、注音或圆弧排版时，请使用 STAR 渲染。

调用 `prepare(data, stop)` 或 `prepare_image(data, stop)` 期间，调用方须独占文档。[后端](../../../src/platform/text_font_backend.cpp)会准备所有已解码的文字平面，包括隐藏平面，并返回数量。完成最后一次取消检查后，后端一次性更新所有缓存指针。数据无效、取消或分配失败时保留原指针。文档 DPI 须为 1–9,600，图层和平面 DPI 须为有限正数，图层不透明度为 0–100%，字号为 1–4,096 点，换算后为 1–8,192 像素。换算前先截去 DPI 的小数部分。每张蒙版和底层光栅按完整的 256 × 256 像素块计量。

原生字符串读取器在解码前展开回车符。如果回车后只剩一个字节，插入的换行符可能覆盖它。例如 `A\rW` 得到 A 和一个空行，`A\rWW` 则保留两个 W。[后端测试](../../../tests/text_font_backend_contracts.cpp)还覆盖内嵌 NUL、末尾空行、负锚点和准备多个平面时出错的情形。

| 用途 | 定位与合成 |
| --- | --- |
| [普通显示](../../../tests/text_display_properties_contracts.cpp) | `prepare` 要求平面与页面 DPI 相同。几何使用局部坐标，图层 DPI 不参与缩放。空文字不绘制引线。引线端点在右侧时，字形框向左移一个框宽，引线连接到底行。 |
| [图像和缩略图](../../../tests/text_image_dpi_contracts.cpp) | `prepare_image` 还接受不同 DPI。各轴先将图层位置与锚点相加，乘以页面 DPI 与平面 DPI 的比值，再向零截断。蒙版采用绝对坐标，移动图层后需要重新准备。 |
| [预览](../../../tests/text_view_dpi_contracts.cpp)和[平面视图](../../../tests/text_plane_view_contracts.cpp) | DPI 不同时，预览复用位图尺寸，按未经缩放的图层位置加锚点定位，同时按位图和目标范围裁剪。平面视图保留可见文字的颜色，图层模式 2 和 4 仍会阻止继续向下合成。 |
| [动检](../../../tests/text_motion_check_contracts.cpp)、[透光台](light-table.zh.md)和[光栅导出](image-output.zh.md) | 显式指定平台字体后，各自按缩放后的位置生成私有蒙版，不依赖现有显示缓存。 |
| [图层转换](../../../src/document/layer_plane.cpp)和[打印](printing.zh.md) | 转换时按目标 DPI 和完整浓度写入，再将图层 XY 归零。CEL 打印使用未经缩放的位置。 |

[蒙版合成器](../../../src/tools/text_mask_terminal.cpp)分别保留字形和引线。普通显示先画字形，再将引线画在字形后方，两次都应用图层浓度。在 50% 浓度用例中，仅字形部分的 8 位或 16 位 alpha 分别为 127 和 32,767，重叠处则为 191 和 49,151。因此先合并再统一应用不透明度会改变结果。子平面的浓度、模式、固定颜色和 Adjust 不会改变蒙版的着色。可查看[浓度用例](../../../tests/text_density_contracts.cpp)。
