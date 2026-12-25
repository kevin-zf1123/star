# 用 Stylos 钢笔画矢量线

[English](../stylos-vector-pen.md)

选中可见、未锁定的矢量作画层或修正层，再选择主线或色描平面。钢笔保存线条的中心线和宽度。要在位图上作画，见[光栅笔迹](reference/raster-strokes.zh.md)。要修改封闭区域内的颜色，见[矢量上色](reference/vector-paint-commands.zh.md)。

## 画一笔，重开后检查，再撤销

这个 C++ 示例创建一张 64 × 64、144 dpi 的画张，从 (8, 8) 到 (24, 8) 画一条水平线。它将画张编码再解码，检查线宽，然后在原文档中撤销这一笔。

```cpp
#include <retas/stylos_pen.hpp>
#include <retas/stylos_vector_layer.hpp>
#include <retas/vector_geometry.hpp>
#include <array>
#include <bit>

int main() {
    using namespace retas;
    auto data = make_document(64, 64, 32, 144);
    data.dga = true;
    data.layers = {make_stylos_vector_drawing_layer(data.base, default_application_preferences())};
    Document doc(std::move(data));
    StylosPenSettings settings;
    settings.width_px = 5;
    settings.sampling = false;
    const std::array<VectorBrushStrokeSample, 2> points{{
        {{8, 8}, 1}, {{24, 8}, 1}
    }};
    if (!execute_stylos_pen(doc, settings, 0xffff000000000000ULL, points))
        return 1;
    const auto saved = encode_cel(doc.data);
    const auto reopened = decode_cel(saved);
    const auto graph = decode_vector_line_archive(reopened.layers.at(0));
    if (graph.lines.size() != 1 ||
        std::bit_cast<float>(graph.lines.front().value.half_width_bits) != 40.0f)
        return 2;
    doc.undo();
    return decode_vector_line_archive(doc.data.layers.at(0)).lines.empty() ? 0 : 3;
}
```

[图层创建函数](../../src/document/layer_plane.cpp)默认选中主线。路径坐标的单位是 1/16 像素，因此两个端点为 (128, 128) 和 (384, 128)。半线宽为 `5 × 16 / 2 = 40`。读取时按 IEEE 754 单精度浮点数解释保存的位模式。要从线条找到对应的曲线记录，见[矢量路径](reference/vector-paths.zh.md)。

## 从命令行重放手势

下面的[命令行示例](command-line.zh.md)需要一张当前平面可以画矢量线的 DGA。默认视图中一个窗口像素对应一个作画像素。第一条命令使用窗口坐标和 [0, 1] 范围的压力。第二条命令使用**原始坐标**，尝试把线条从 (12, 10) 推到 (12, 16)。最后一条命令渲染结果。

```sh
p=build/core/paintman_process
out=$(mktemp -d)
"$p" drawing.dga "$out/ink.dga" stylos-pen --pen-px 5 --sampling 1 --sampling-level 4 \
  --pressure-on 1 --color64 ffff889977665544 \
  --pen-sample 8 8 0.2 --pen-sample 12 10 0.5 --pen-sample 24 16 0.8
"$p" "$out/ink.dga" "$out/push.dga" line-push --point-raw 192 160 --point-raw 192 256 \
  --push-mode fixed-ends --push-power 5 --px 6
"$p" "$out/push.dga" "$out/preview.png" render
```

钢笔操作看 `performed`。推线时，`hit` 表示按下时是否命中线条，`performed` 表示是否做了编辑，`history_recorded` 表示是否记入撤销栈。生成了文件也应核对这些字段。要指定其他目标，用从零开始的 `--layer` 和 `--plane`。

## 选择单位与笔压

[`StylosPenSettings`](../../include/retas/stylos_pen.hpp) 分开保存物理尺寸和像素尺寸。要用毫米，开启 `VectorBrushStrokeView::physical_width`。[钢笔](../../src/tools/vector/stylos_pen.cpp)按当前图层的 DPI 换算线宽。例如在 200 dpi 的图层上，1.27 mm 的钢笔直径为 10 像素，原始半线宽为 80。页面设为 100 dpi 也一样。

| 设置 | 取值 | 作用 |
| --- | --- | --- |
| 线宽 | 1–100 px 或 0.01–10 mm | 初始值分别为 5 px 和 0.5 mm。 |
| 采样 | 1–20 级，默认 4 | 对最近最多五个位置和压力取平均，再拟合曲线。关闭平均后仍会按 1 级拟合。 |
| 笔压 | 归一化的数位笔采样值 | 沿笔迹改变宽度。关闭后输入强度为一。 |
| 起笔和收笔 | 开启时为 1–2,000 px 或 0–200 mm | 沿路径距离调整线宽。两段重叠时，峰值按两段长度的比例分割整笔。 |
| 直接描画 | 开或关 | 跳过平均、起收笔、尖角强化、辅助线和磁吸，仍可用笔压控制大小。 |

[笔压接口](../../include/retas/pressure_setting.hpp)用保存的 256 字节查找表映射数位笔采样。鼠标输入返回一。普通拖动会把映射后的零压力抬到 1/256。命令行直接接收映射后的压力。`--stylos-platform` 可选 `win32` 或 `mac-i386`，控制重放手势时的数值运算方式。

笔压文件包含四对小端坐标、查找表和小端控制点数。导入时保留 292 字节记录中的表。编辑两到四个控制点后，调用 `rebuild_pressure_setting` 重算查找表。见[笔压命令示例](reference/raster-strokes.zh.md)。

## 从落笔到写回

1. 落笔时，[STAR](../../src/studio/project/gesture.cpp) 在固定色矢量平面上使用该平面的墨色。底层函数使用调用方传入的颜色。子平面的 DPI 为图层的 16 倍，光栅宽、高和位深均为零。图层决定在页面上的位置。
2. [输入映射](../../src/tools/vector/vector_brush_stroke.cpp)先考虑绘制区原点和视图变换，再扣除图层位置。按下时命中尺规、辅助线或网格会约束这一笔。自由描画时可以吸附到已有线条。
3. 已有可用的画面缓存且手势满足条件时，[增量预览](../../src/tools/vector/ink_stream.cpp)只更新笔尖附近。存在选区、按下时按着 Shift，或已开启磁吸时，走通用路径。独立使用 `StylosStrokePreview::move` 时，如果新采样没引起可见变化，返回值可能为空。
4. 最后一个采样代表松笔。输入处理会把端点重复送入平滑窗口四次，再确定终点。开启笔压时，普通松笔以零压力结束。若落笔和松笔重合，会给终点加一个小位移并沿用前一次压力。
5. 命令按方向将曲线追加到目标平面。有[选区](reference/selections.zh.md)时先按选区裁切。写回前会复查文档、当前图层和平面、选区和临时作画状态。显示回调若已更换目标，命令会放弃过期结果，保留较新的画稿。

### 吸附和连接线头

[钢笔磁吸](../../src/vector/geometry/vector_magnet.cpp)在落笔时能吸附线身。自由移动时，在四分之一搜索半径内寻找线头。锁定线条后，在该线上使用完整半径。移动时按 Shift 可临时反转磁吸。松笔时的 Shift 状态也决定是否自动接线。重放时用 `--pen-shift-sample` 标记按有 Shift 的采样点。

完整搜索半径按原始单位计算，等于 `(采样级别 + 2) × 倍数`。关闭采样时按 1 级计算，直接描画的半径为零。三档强度分别使用 8、12、20。采样 4 级、强度 2 档时，半径为 72 个原始单位，即 4.5 个图层像素。松笔时在笔迹蒙版范围内查找接头。松笔后再单独修线，见[连接和平滑](reference/vector-strokes.zh.md)。

### 连续编辑和撤销

在兼容的同一目标上连续传入同一个 `StylosPenHistoryGroup`，可以把多笔合成一条撤销记录。每一笔完成后都能立刻撤销。回放历史后再次作画会开始新记录。省略这个参数则每笔独立。[钢笔用例](../../tests/stylos_pen_contracts.cpp)覆盖起收笔、辅助线优先级、混合 DPI、接线和过期输入。

[`StylosLinePushSession`](../../include/retas/stylos_line_push.hpp) 支持固定两端、固定远端、两端自由或整线平移。让文档在会话期间保持有效，先检查 `hit()`，再用 `move` 或 `move_with_pressure` 更新私有副本，通过 `preview_data()` 显示预览。`finish` 提交，`cancel` 放弃。推线变形时，`pinch_level` 大于零会将原点固定在落笔处。要让笔压控制范围，还需开启 `LinePushSettings::pressure`，并向 `move_with_pressure` 传入有限的正压力。输入零会沿用上次的值。整线平移模式按相邻输入的位移移动整条线。见[推线用例](../../tests/stylos_line_push_contracts.cpp)。
