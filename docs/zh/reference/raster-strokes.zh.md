# 光栅笔触、笔压与仿制

[English](../../reference/raster-strokes.md) · [文档索引](../README.zh.md)

在 STAR 中选择「画笔」或「铅笔」即可在光栅平面上绘制。「橡皮」擦除内容，「复制图章」复制局部图像。绘制直线段或可编辑的轮廓见[直线、曲线与图形](drawing-tools.zh.md)。

## 选择笔触和目标

[STAR 手势处理代码](../../../src/studio/project/gesture.cpp)在落笔时确定当前平面、选区和线宽单位。普通光栅平面与画布分辨率相同。在支持的精细线平面上，程序按平面倍率放大半径和坐标，再按文档网格检查选区覆盖。例如，在 8 倍平面上，一个文档像素沿每条轴各有八个采样位置。

| 工具或配置 | 笔迹由什么决定 |
| --- | --- |
| 铅笔 | 核心从一像素的硬方形笔尖开始。STAR 取设定的像素宽度或换算后取整的物理宽度作为直径，限制在 1–4096 像素。压力始终为满值。 |
| 光栅上的钢笔 | STAR 使用钢笔的宽度、大小压感和采样设置，笔尖为硬圆形。直接绘制时关闭平滑。 |
| 画笔 | 核心默认使用 30 px 或 3 mm 的圆头，硬度 100，间隔 15，直接复制颜色。 |
| 核心喷枪配置 | `AirbrushToolSettings` 默认间隔为 25，启用混合、亚像素定位和圆形抗锯齿。 |
| 橡皮 | [橡皮配置](../../../src/tools/raster/eraser_stroke.cpp)使用硬圆形或方形笔尖。压力可改变大小。与视图同步时，宽度除以缩放倍率。 |

[铅笔颜色处理](../../../src/tools/raster/pencil_stroke.cpp)先读取落笔处的像素。普通平面上，如果该处与选中的颜色相同，这一笔会改用透明色。64 位光栅只比较各通道的高字节。按住笔画备用修饰键（默认为 Shift）可跳过同色检查。1 位目标上，纯白用于清除。仅编辑透明度时，工具把起点的透明度与当前颜色的加权灰度 `(4897R + 9611G + 1876B) >> 14` 比较。设有固定颜色的平面可以用固定色预览，最后写入选中色。

## 从输入采样到覆盖范围

这个 C++23 示例在独立的 64 × 64 光栅上画一条黑线，并检查原图仍然透明。

```cpp
#include "retas/raster_stroke_session.hpp"

int main() {
    using namespace retas;
    Raster image(64, 64, 32, 144);
    RasterStrokeSettings brush;
    brush.width_px = 5;
    RasterStrokeSession stroke(image, configure_raster_stroke(brush, {}), Pixel::rgba8(0, 0, 0));
    if (!stroke.begin({8, 8}).handled || !stroke.append({24, 8}).handled)
        return 1;
    const auto end = stroke.finish({40, 8});
    return end.handled && !end.cancelled && stroke.changed() &&
           stroke.raster().pixel(16, 8).a == 65535 && image.pixel(16, 8).a == 0 ? 0 : 1;
}
```

[RasterStrokeSession](../../../include/retas/raster_stroke_session.hpp)接收源光栅、[运行参数](../../../include/retas/raster_stroke.hpp)、颜色，以及可选的选区、写入模式、最终颜色和约束。会话保留原始像素、工作光栅、8 位覆盖图和冻结的选区。`raster()` 返回借用的引用。需要长期保留结果时，请在销毁会话前复制。

1. `begin(point, pressure)` 记录首个采样点和参考色。后续线段产生第一个笔印。
2. `append` 更新预览。启用原地重复后，调用 `repeat` 并传入自起笔以来的毫秒数。位置必须相同，距离上次接受的重复或起笔时间必须**超过** 100 毫秒。
3. `finish` 完成最后一段。启用了大小或不透明度压感时，抬笔强度为零。两项都关闭时为一。`cancel` 让会话重新返回原始光栅。
4. 调用方负责提交。STAR 重新核对画稿、选区和平面身份，比较完成的光栅与原图，在笔迹有变化时记录一步撤销。落笔期间的预览只保留在会话中。

[直接绘制](../../../src/tools/raster/raster_stroke_session.cpp)沿采样点之间的整数网格推进并插值压力。亚像素配置按十六分之一像素推进，返回的距离也用这个单位。[采样绘制](../../../src/tools/raster/raster_stroke_sampling.cpp)构造临时曲线，抬笔时替换暂定的末段，按材质分别跟踪间隔和渐隐。采样级别为 1–20，基础容差是 $64+8\,\mathrm{level}^2$ 个原始单位。启用[尺子、参考线或网格约束](../../../src/tools/raster/raster_stroke_constraints.cpp)也会走材质绘制路径。起点命中尺子时优先沿尺子绘制，有约束的笔触关闭渐隐。

在[画笔计算](../../../src/tools/raster/raster_stroke.cpp)中，$r$ 是像素宽度的一半，或 $\mathrm{dpi}\,w_{\rm mm}/50.8$。启用大小压感时，$p$ 是映射后的压力，否则为 1。设硬度 $h$ 在 0–100 之间，间隔为 $i$，则

$$
r_{\rm dab}=rp\,[1+0.75(100-h)/100],\qquad
s=2rp\,\max(i,0)/100.
$$

渲染器用单精度浮点数保存半径。方形笔尖（`pattern_raw = 0`）将硬度固定为 100。20 px 的硬画笔在大小压感为一半、间隔为 25 时，半径为 5 px，理论间距为 2.5 px。不透明度压感独立改变权重。降低硬度会扩大笔印，间距仍按施加压力后的原始直径计算。

## 遮罩与像素存储

选区限制覆盖范围。启用 `mask_mode_raw` 且目标允许时，[像素处理代码](../../../src/tools/raster/raster_stroke_pixels.cpp)还会把原图颜色与落笔时采集的参考色比较。普通模式比较 RGBA 高字节，并将两个完全透明的像素视为相同。仅编辑透明度时只比较透明度。白色透明模式还把两个纯白 RGB 像素视为相同，不考虑透明度。

| 位深 | 颜色写入 | 普通直接擦除 | 延后擦除 |
| --- | --- | --- | --- |
| 1 / 2 / 8 | 1 位在透明度大于 127 时置位，2 位在大于等于 127 时写入黑色编码 3，8 位存覆盖字节 | 清除 | 清除 |
| 16 | 不透明灰度，`floor((R8 + 4G8 + 2B8) / 7)` | 保持原样 | 字节清零 |
| 24 | 不透明 BGR | 保持原样 | 白色 |
| 32 / 64 | 按配置复制、混合或加权写入通道 | 透明白 | 透明白 |

仅编辑透明度时，直接擦除在 32/64 位平面上清除透明度并保留 RGB，在 1/2/8 位写满覆盖，在 16/24 位写不透明黑。延后擦除使用已完成的区域遮罩。底层处理不同 DPI 时，按目标分辨率与覆盖图分辨率之比的整数部分放大遮罩，跳过分辨率更低的目标。颜色写回会缩放矩形的各条边，并按相同坐标读取覆盖值。

`writeback_mode_raw` 为 0 时，最终复制会把非零的墨色透明度提升到完全不透明。模式 1 使用混合。模式 2 先加权绘制笔印，最后直接复制。铅笔在线条平面上的独立写入路径在 8 位时使用 `255 - red8`。

## 校准和交换笔压

在 STAR 中打开「笔压校准」或「倾斜度校准」，在试画区内绘制。[校准编辑器](../../../src/studio/app/pressure.cpp)按数位板型号保留草稿。应用后会更新这个对话框里改过的所有型号。画布按厂商和产品查找笔压响应，向笔输入路径传入映射值。鼠标绘制使用满值。

兼容文件使用 [PressureSetting](../../../include/retas/pressure_setting.hpp) 保存四个点槽、活动点数量和一张 256 字节的查找表。默认点为 `(0, 0)` 和 `(255, 255)`，查找表为恒等映射。`rebuild_pressure_setting` 接受二至四个活动点，坐标范围为 0–255，保留输入顺序。两点生成一条截距经量化的直线。三点或四点时，[构造器](../../../src/tools/raster/pressure_setting.cpp)在 `k = 0…1023` 上按 `k/1024` 用 de Casteljau 算法采样。同一索引以后写入的结果为准。

对 $[0,1]$ 内的有限数位笔压力 $x$，索引是 $\lfloor255x\rfloor$。映射器将该字节乘以 $1/255$ 的双精度近似值。鼠标输入返回 1。会话中以 `*_raw_pressure` 结尾的方法在每个事件上使用调用方传入的表。映射出错时保留上次接受的采样。

| 存储 | 内容与重载行为 |
| --- | --- |
| 外部文件 | 字节 0–31 为四对小端有符号 32 位 X/Y 坐标。32–287 为查找表，288–291 为小端有符号数量。导入时保留表并忽略尾随数据。导出写入 292 字节。 |
| [原生偏好](../../../src/io/preferences/pressure_setting.cpp) | `Data\PressureSetting` 用大端保存 `CtrlCount` 及活动点对，键名为 `CtrlPoint%d1` 到 `CtrlPoint%d4`。`%d` 是键名的字面内容。加载时重建查找表。打开失败保留当前设置，活动点缺失或格式错误时恢复默认值。 |

[笔压命令](../../../src/cli/pressure_workflow.cpp)接受 `--input-kind file|pff|native`，输出类型还可选择 `none`。用 `--rebuild` 重新生成导入的表，用 `--dump-table` 查看表，或用 `--input-source mouse` 检查满值路径。

## 复制局部图像

选择「复制图章」后，点按画稿设置首个源点。按住 Alt 单击可以重设，也可启用下一次接触选取源点。「对齐图章」保留相对首个目标的偏移，「固定源点」每次都从指定源点开始。[画布](../../../src/studio/app/canvas.cpp)按画稿记录这些锚点。例如源点为 `(20, 20)`，首次目标为 `(20, 50)`，垂直偏移为 30 像素。第二次用对齐图章在 `(40, 50)` 落笔时，从 `(40, 20)` 开始取样。

处理文件时，[StampTool](../../../include/retas/stamp_tool.hpp)持有共享源文档，并记录图层、平面和整数锚点。每次调用 `begin_sample` 都会冻结源像素，因此重叠复制读取落笔前的图像。用 `update_sample` 传入中间采样点，以 `finish` 传入抬笔位置。替换已绑定的平面后需要重新取样。调用方要串行访问文档。图章的 `raster()` 返回独立的预览副本。

[图章实现](../../../src/tools/stamp_tool.cpp)按 DPI 缩放并向零截断，把各锚点从所属图层的像素坐标转换到各自的平面网格，随后每个目标像素复制一个源像素。[图章设置](../../../include/retas/stamp_tool_preferences.hpp)默认为 30 px 或 3 mm，硬方形笔尖，间隔 25。像素宽度用整数除以二得到半径。图案 0 是硬方形，图案 1 是硬度 0–100 的圆形。1/2/8 位目标读取源透明度和高斯权重，16/24 位读取未加权的 RGB，32/64 位应用不透明度权重，在仅编辑透明度时保留目标 RGB。图章遮罩每次落笔都会重新取参考色，逐点比较正在变化的目标。

源位深为 1、2、8、16 或 24 位时，锚点和实际取样位置都需要已有的物理图块。32/64 位源缺失时返回透明白。裁剪后的几何范围非空就会记录一步撤销，即使所有像素都被遮罩挡住。这一步也会恢复绘制期间分配的选区块。取消、源数据过期或读取失败都会丢弃整个候选结果。

## 试用笔压与仿制

从仓库根目录运行。第一次笔压采样得到 `127/255`，三点曲线把同一个输入映射为 `149/255`。最后两条命令画一条线，再将其中一段向下复制 30 像素。

```sh
p=build/core/paintman_process
out=$(mktemp -d)
"$p" - - pressure-setting --sample 0.5
"$p" - "$out/curve.bin" pressure-setting --point 0 0 --point 32 255 --point 255 80
"$p" "$out/curve.bin" - pressure-setting --sample 0.5
"$p" tests/fixtures/blank_001.cel "$out/mark.cel" line \
  --start-raw 160 320 --end-raw 640 320 --pen-px 5
"$p" "$out/mark.cel" "$out/copy.cel" stamp \
  --source-point 20 20 --stamp-point 20 50 --stamp-point 40 50 \
  --pattern 1 --hardness 100 --pen-px 8
```

用 `--source` 指定另一个 CEL，或用 `--source-layer` 和 `--source-plane` 选择另一个平面。`--stamp-point` 提供满值压力。`--stamp-sample x y pressure` 传入实测值。多点笔画的最后一个采样点只提供抬笔位置。

相关测试包括 [STAR 手势](../../../tests/studio/gesture.cpp)、[笔触会话](../../../tests/raster_stroke_session_contracts.cpp)、[像素写入](../../../tests/raster_stroke_pixels_contracts.cpp)、[笔压编解码](../../../tests/pressure_setting_contracts.cpp)和[图章命令行](../../../tests/stamp_process_cli_contracts.cpp)。
