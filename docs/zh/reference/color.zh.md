# 跨张替换颜色和保存色样

[English](../../reference/color.md) · [文档索引](../README.zh.md)

在[色指定表](../../../src/studio/app/color_chart.cpp)打开**查找替换颜色…**，选择**当前画张**或**时间轴多选范围**。先从选区中去掉固定的画张和只读参考。同一张画在时间轴上曝光多次，也只处理一次。此命令处理符合条件的 32 位、64 位光栅和矢量上色记录。要修改 DGA 作画线，见[矢量改色](vector-color.zh.md)。

1. 用 `#RRGGBB` 或 `#RRGGBBAA` 填写不同的查找色和替换色。例如把不透明黑色换成红色，填 `#000000` 和 `#FF0000`。各条启用的规则需要不同的查找色。
2. 点**查找**。[STAR](../../../src/studio/app/replace.cpp) 会列出涉及的画张、像素和矢量颜色记录的数量。找不到匹配项时，检查透明度和平面色值。显示用的色彩配置会影响屏幕上的观感。
3. 要复用这组规则，先点**保存 .src…**。
4. 点**替换匹配项**，应用修改并关闭对话框。每张有变化的画稿各记一条撤销记录。

## 对照两张图生成规则

在仓库根目录运行下面的[命令行示例](../command-line.zh.md)，结果全部写入新建的临时目录。

```sh
p=build/core/paintman_process
out=$(mktemp -d)
src=tests/fixtures/tile_adjacent_marks_2340x1654_144dpi.cel
"$p" "$src" "$out/diff.src" color-replace-generate --reference tests/fixtures/blank_001.cel
"$p" "$src" "$out/changed.cel" color-replace --rules "$out/diff.src"
"$p" - "$out/red.src" color-replace-rules --replace-row ffff000000000000 ffff00000000ffff 1
"$p" - "$out/prefs" color-prefs-native --use-alpha 1 --foreground64 808000000000ffff \
  --assign-palette 3 foreground --palette-out "$out/palette.scs" --save-policy native
```

前两条命令先比较带标记的画张和空白页，再将生成的规则用于原画张。预期结果为 `modified=1`、`changed_pixels=38`。生成器在合成后的 8 位图像上逐坐标比较像素。同一个来源色对应多种结果时，取首次遇到的不同颜色。最多生成 255 条规则。

第三条命令建立一条启用的黑转红规则。最后一条把前景色设成半透明红色，拷贝到第四个色样。位置从 0 开始计数。**先启用透明度**，再设置颜色。

| 使用位置 | 编码 | 红色，8 位透明度为 128 |
| --- | --- | --- |
| STAR 对话框 | `#RRGGBBAA` | `#FF000080` |
| `CurrentColorService::set32` | `AABBGGRR` | `0x800000FF` |
| `color_state_word` 和命令行颜色参数 | `AAAABBBBGGGGRRRR` | `808000000000ffff` |

[CurrentColorService](../../../include/retas/color_state.hpp) 的初始前景色为黑色，背景色为白色。`set32` 将每个字节乘以 257 扩展到 16 位。禁用透明度会将两种颜色都变成不透明，重新启用后保留这一结果。取色会拷贝色值。向色板赋值只更新一个色样。向色指定表赋值时保留名称，即使颜色相同也会记录一次编辑。色指定表的模式位 `4` 可保护该项。状态更新后，由调用方分发返回的颜色和透明度事件。

## 选择文件格式

| 内容 | 读写方式 | 注意事项 |
| --- | --- | --- |
| [80 个色样](../../../include/retas/palette.hpp) | `palette-convert`，SCS 或 CPF | 导入时只替换色样，保留当前色组和颜色模式。 |
| [带名称和分页的色指定表](../../../include/retas/color_chart.hpp) | `color-chart-convert`，RCC 或 CCF | `color-chart-extract` 找到颜色才写文件。每份色指定表的撤销历史独立。 |
| [替换规则](../../../include/retas/color_replace.hpp) | `color-replace-rules`，SRC 或 CRF | SRC 保留 16 位 RGBA 通道和完整启用值。CRF 只存 RGB 高字节和启用值的低 16 位。 |

转换色板和色指定表时，`--save-policy safe` 会拦截损失精度的转换。`native` 按目标格式的常规方式转换。`exact` 要求使用原格式，且序列化内容保持不变。

[原生偏好设置](preferences.zh.md)把当前颜色存入 `Data/AppColor`，色样存入 `Data/ColorPalette`。色指定表的 A 到 E 槽位使用 `ColorChartPalette/ColorChartPaletteA` 至 `ColorChartPaletteE`。显隐字段的实际拼写为 `ColorChartPaletteVisivle`。要在[批处理条目](batch-processing.zh.md)中修改替换规则，用 `color-replace-prefs-native --pref-subkey` 指定该条目的路径。

色指定表的相对路径从进程工作目录开始解析。用 `--pref-code-page` 指定引用路径的编码。各槽位独立打开文档。文件缺失时保留槽位的显隐状态并打开空表。读取失败时清除 RCC 的引用，保留 CCF 的引用。[偏好设置写入器](../../../src/io/preferences/color_preferences.cpp)在写第一个文件前检查五个路径。写入出错时，之前已保存的文件会保留。

## 一次替换多份打开的文档

[ColorReplaceTransaction](../../../src/document/color_replace_transaction.cpp) 接收文档的共享指针并拷贝规则。下面的例子给出同一张画的两次引用，替换一个像素，然后验证一次撤销即可还原。

```cpp
#include <retas/color_replace_transaction.hpp>

int main() {
    using namespace retas;
    const auto black = Pixel::rgba8(0, 0, 0);
    const auto red = Pixel::rgba8(255, 0, 0);
    auto doc = std::make_shared<Document>(make_document(1, 1));
    doc->data.active_plane()->raster->set_pixel(0, 0, black);
    const std::array targets{doc, doc};
    const ColorReplaceRules rules{{black, red, 1}};
    ColorReplaceTransaction job(targets, rules);
    job.execute();
    if (job.results().size() != 1 || job.results()[0].changed_pixels != 1)
        return 1;
    job.publish();
    if (doc->data.active_plane()->raster->pixel(0, 0) != red || !doc->can_undo())
        return 2;
    doc->undo();
    return doc->data.active_plane()->raster->pixel(0, 0) == black ? 0 : 3;
}
```

捕获和提交要与文档编辑串行执行。先结束浮动选区、文字、画框和消失点编辑。工作线程可以调用 `execute` 处理私有副本。`publish` 复查所有文档，接回当前选区和运行状态，再换入有变化的副本。第一次交换前，如果任一目标已被改动、任务取消或发生异常，整批结果都不会写回。重试时新建任务。

[替换函数](../../../src/document/color_replace.cpp)也处理符合条件的隐藏图层。每个原色只匹配一次。通过内核接口载入的重复查找色按第一条启用规则处理。在矢量层中，处理的是 Paint（`0x21200000`）的颜色记录。32 位渐变线（`0x11110001`）跳过透明和白色像素，按 RGB 匹配并保留原透明度。64 位光栅使用全部四个通道。白色视为空白的模式下，白色和透明色按同一个空色处理。替换透明色可能给整页分配图块。

命令行处理多张时，每增加一张就添加一组 `--target input.cel output.cel`。工具先准备好全部输出，再逐个原子替换文件。后续写入失败时，已经写好的文件会保留。见[替换流程测试](../../../tests/color_workflow_contracts.cpp)和[命令行用例](../../../tests/color_workflow_cli_contracts.cpp)。
