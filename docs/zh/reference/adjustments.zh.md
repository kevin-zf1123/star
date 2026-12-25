# 读取和编辑 CEL 调整图层

[English](../../reference/adjustments.md) · [文档索引](../README.zh.md)

CEL 的 Adjust 图层给下方图层提供颜色查找表。合成画面时使用这张表，原像素保持不变。要给 STAR 的图层或组挂效果，见[滤镜栈](../spider-effects.zh.md)。要把结果写入光栅，见[应用兼容滤镜](filter-application.zh.md)。

## 反转一个颜色通道

下面的示例在普通光栅层上方加一个色阶调整，反转红色通道的输出端点，再核对合成结果和原像素。

```cpp
#include <retas/layer_plane.hpp>

int main() {
    using namespace retas;
    auto page = make_document(2, 1, 64);
    const Pixel input{0x6400, 0x3cff, 0x14ab, 65535};
    page.active_plane()->raster->set_pixel(0, 0, input);
    LayerCreateOptions options;
    options.family = 0x40000200;
    auto layer = make_layer(page.base, options);
    LevelSettings levels;
    levels.channels[1].output_low = 255;
    levels.channels[1].output_high = 0;
    AdjustParameters p;
    p.kind = FilterKind::Level;
    p.settings = levels;
    layer.planes.at(0).specific = encode_adjust_parameters(p);
    page.layers.push_back(std::move(layer));
    const auto image = page.composite(64);
    return image.pixel(0, 0) == Pixel::rgba8(155, 60, 20) &&
           page.layers.at(0).planes.at(0).raster->pixel(0, 0) == input ? 0 : 1;
}
```

[普通光栅的合成函数](../../../src/canvas/adjust_render.hpp)用 RGB 各通道的高字节查一张 256 项的表，再把查表值乘以 257 还原成 16 位通道。红色从 100 变为 155。绿色通道的表保持原值，但 `0x3cff` 经过上述换算后仍会变成 `0x3c3c`。透明度按原有合成方式处理。三种接口的精度差异见[颜色滤镜](filter-color.zh.md)。

检查已有画张时可以运行 `build/core/paintman_process input.cel output.png render --png16`。[命令行测试](../../../tests/adjust_render_cli_contracts.cpp)用同一组像素检查两种 PNG 位深，包括全透明像素中保留的 RGB。

## 确认影响范围

[`prepare`](../../../src/canvas/adjust_render.cpp) 从最高下标到零遍历完整的图层数组。可见 Adjust 图层（`0x40000200`）按**存储顺序**依次合并可见平面（`0x40000010`）的查找表。每个平面都以上一步结果为输入。图层专用数据开头的大端有符号整数决定生效范围。

| 取值 | 影响范围 |
| --- | --- |
| 零 | 影响下方所有图层，遇到其他调整时继续叠加。 |
| 非零 | 记住进入本层时的映射。对下一个普通图层应用新结果，随后恢复记下的映射。 |

例如一次性调整的下方依次是隐藏画张、可见背景，隐藏画张会消耗这次调整，背景沿用之前的颜色。即使导出时排除了该画张，结果也相同。连续遇到两个可见调整层时，后一个决定是否恢复。隐藏调整层不改变这个决定。

与页面 DPI 一致的普通光栅层会逐平面查表。线稿、上色、形状和尺规图层先绘制本层内容，查表后再合成到页面。图层重叠时，查表时机会影响结果。[光栅导出](image-output.zh.md)有独立的重采样和颜色映射顺序，其中的位图线稿路径跳过这些查找表。

## 解码平面

[`AdjustParameters`](../../../include/retas/adjust_plane.hpp) 保存类型、设置，以及通道、参数区和外层结构中未解析的尾部字节。平面数据以一个大端 32 位类型编号开头。非零类型后接带长度的数据段。

| 类型 | 从文件重建查找表时的行为 |
| --- | --- |
| 1，对比度 | 先改对比度，再改亮度。两个参数分别检查，超出 −127 到 127 的一项按零处理。 |
| 2，色阶 | 依次读取总通道、红、绿、蓝，最多四组。先查对应颜色通道，再查总通道。 |
| 4，色调曲线 | 最多四条曲线。样条曲线每条 2–32 个点，贝塞尔曲线每条 2–10 个点。 |
| 0、除尘（`0x8000`）或未知类型 | 保持原值映射。除尘仍读取三个标量。未知非零类型按段长跳过。 |

部分已知效果需要调整平面没有的像素缓冲。启用 `8`、`0x10`、`0x20`、`0x40`、`0x80`、`0x100`、`0x200`、`0x1000`、`0x2000` 或 `0x4000` 时，从文件重建相应的表会报错。复制文件时保留其参数。要查看其他图层，可以在工作副本中隐藏该平面。

## 选择编辑方式

| 目的 | [文档方法](../../../src/document/document.cpp)和结果 |
| --- | --- |
| 追加对比度、色阶或色调曲线 | `execute_adjust_filter` 采用 `Direct` 模式时建表、追加平面并记录这次添加。撤销会移走该平面，重做会选中它。 |
| 更新已有调整项 | `accept_adjust_settings` 保留类型和文件中的尾部数据。对于三种查表调整，会重新计算映射，并记录可撤销的参数修改。 |
| 直接编辑文件参数 | `set_adjust_parameters` 为可配置的调整项记录编辑。高斯模糊和除尘保留已有的运行时查找表。 |
| 按当前选区刷新查找表 | `bind_adjust_plane` 返回绑定是否成功。返回假时保留原表。 |

`AcceptedSettings` 模式处理设置对话框确认后的结果。高斯模糊和除尘会保留一个用原值映射的新平面，添加操作不进入历史。其他可配置类型会释放临时平面。对已有的高斯模糊或除尘平面确认设置时，保留原表且不记参数历史。绑定除尘时返回假。绑定高斯模糊时，选区不相交则返回假，相交或未限制选区则报错。

`accept_adjust_settings` 的返回值只表示序列化字节是否变化。确认相同参数时可能返回假，画稿仍会被标记为已修改。

运行时缓存将不可变的查找表和生成它的完整参数字节放在一起。快照可以共享缓存。参数字节不符时，绘制函数重新读取保存的参数。CEL 和 DGA 只存参数。重开后，可见的高斯模糊平面缺少运行时缓存，会使 `has_unrendered_content()` 返回真。除尘可以重建原值映射。[调整测试](../../../tests/adjust_render_contracts.cpp)覆盖查表顺序、撤销、编辑期间来源变化和分配失败。
