# 用除尘去掉杂点、填补小孔

[English](../../reference/filter-dust.md) · [文档索引](../README.zh.md)

用 `DustMode::Opaque` 去除孤立墨点，用 `Transparent` 填补封闭小孔，用 `ExactColor` 替换小块同色区域。[普通滤镜](../../../include/retas/filters.hpp)和[范围工具](../../../include/retas/filter_tools.hpp)共用扫描线算法，各自的参数、目标和撤销规则不同。

去掉一个像素的杂点时，要在它四周都留出空间。以下 C++23 示例擦除 5 × 5 光栅的中心点。若把工作矩形限制在该像素本身，杂点会留在原处。

```cpp
#include "retas/filters.hpp"

int main() {
    using namespace retas;
    Raster image(5, 5, 32, 100);
    image.set_pixel(2, 2, Pixel::rgba8(0, 0, 0));
    DustSettings dust{.mode = DustMode::Opaque, .size_px = 1, .use_millimeters = false};
    auto result = apply_filter(image, FilterKind::Dust, dust);
    return result.modified() && result.changed_pixels == 1 &&
           image.pixel(2, 2) == Pixel{} ? 0 : 1;
}
```

## 选择目标和尺寸

| 入口 | 目标与单位 | 结果 |
| --- | --- | --- |
| `apply_filter` 或 `apply_filter_region` | 光栅或 `DocumentData` 当前图层。两个字段都须有效，范围为 0–20,000 px 和有限的 0–1,000 mm | 返回 `FilterResult`。非空扫描完成即为 `Applied`，即使字节和图块都没变。裁剪后为空则为 `Unchanged` |
| `Document::apply_dust_filter` | 按[文档选区规则](filter-application.zh.md)处理已标记平面。使用同一套 `DustSettings` | 普通文档历史。映射后工作区为空则为 `WorkerFailed` |
| `apply_filter_tool` 配合 `FilterToolKind::Dust` | 图层局部范围和可选蒙版。`FilterToolSettings::dust_type` 按上文顺序为 0、1、2。只校验选中单位，范围为 1–20 px 或有限的 0.1–2 mm | 返回 `FillResult`，由调用方管理历史 |
| `Document::apply_dust_tool` | 已结算画稿，参数同范围工具 | 填充报告 `performed` 时记录一次区域修改 |

两种尺寸换算都使用平面 DPI。像素尺寸按 `trunc0((double(size_px) / layerDPI) * planeDPI)` 计算。独立光栅的两处 DPI 都取自身值。图层 400 dpi、平面 150 dpi 时，5 px 换算为 1 px。毫米尺寸对 `(size_mm * planeDPI) * 0x1.42850a142850ap-5` 作 [RT 舍入](../../../include/retas/numeric.hpp)。普通滤镜将换算值限制到 0–20,000。工具拒绝非有限值和大于 `INT32_MAX/2` 的结果。换算为零时仍搜索连通分量。

[范围工具](../../../src/filters/filter_tools.cpp)要求图层已解码、可见且可操作，当前平面的不透明度模式不能为 4。至少一个已标记的可见光栅平面须满足 `common.flags[0] != 1`。通过检查后，工具按存储顺序遍历所有符合条件的已标记可见光栅平面，包括忙碌平面。未标记的当前平面不参与。每个平面的 Common 记录和光栅 DPI 须相同。

对图层族 `0x12100001` 的平面，首个属于 `0x11110002` 的兄弟平面若可见，就提供伴随蒙版。若首个匹配项隐藏，则停止查找。蒙版按相同坐标把白色视为透明，其余不透明像素阻止取种子和邻色投票。伴随蒙版的游标每行重置。邻点探测可能影响下一个种子检查，随后还会在种子实际坐标再次检查。

## 判断透明像素

| 位深 | 普通模式 | 白色透明模式 5 |
| --- | --- | --- |
| 1、8 | 原始值为零 | 原始值为零 |
| 2 | 编码 0 | 除 3 以外的编码 |
| 16 | alpha 字节为零 | alpha 字节为零 |
| 24 | 已存储样本全部不透明 | BGR 纯白 |
| 32、64 | alpha 为零 | alpha 为零或 RGB 纯白 |

位深大于 1 时，Opaque 和 Transparent 先对工作区内已有的源图块生成 1 位不透明缓存。位深为 1 或使用 ExactColor 时直接读取光栅。ExactColor 在 1、8 位时比较原始值。RGBA 中所有 alpha 为零的颜色都相等，即使隐藏的 RGB 不同。模式 5 在 RGBA32 上还把白色与零 alpha 归为一类。RGBA64 则单独处理不透明白色。2、16、24 位的相等判断始终为假，因此一次泛洪可能探测整页。

## 跟踪一个连通分量

[除尘处理函数](../../../src/filters/filter_dust.cpp)按行遍历图块，再在每块内按行遍历像素。完全没有图块的源图没有种子。即使选区很窄，也可能需要整页位图、扫描段栈和颜色计数表。

1. 从每个符合条件且未访问过的种子开始扫描线泛洪。扫描段后进先出。首次探测图块时，固定该块在本次泛洪中的比较结果。前瞻和源图读取可能在检查分量大小之前就分配缺块。位图越界读取返回零。
2. 只导出扫描段端点所报告矩形内的位。在单行图像上，该矩形可能与发现像素的最小外接矩形不同。检查大小前就把导出的位标为已访问。已访问位阻止后续选种，但允许后续泛洪经过。
3. 报告矩形的宽和高都不能超过换算后的尺寸，四条边都要严格位于工作矩形内。先用蒙版清理合格分量，再投票。被排除的点可以作为邻点参与。
4. 填充剩余分量，将源图游标移回种子。即使本次尝试被排除，也可能分配源图存储。不透明填充值可以新建目标图块，透明填充值跳过缺失目标块。

### 将蒙版映射到分量

文档滤镜先将选区平移 `selection.origin - layer.origin`，四边乘 `planeDPI / layerDPI`，分别向零截断后裁到平面。状态 0 使用实际载体页面，并保留原点偏移。状态 1–4 使用存储的选区范围。状态 3 和 4 用原始位图清理分量。请求比例为 `layerDPI / planeDPI`，复制单元的比例为 `planeDPI / carrierDPI`，蒙版偏移为 `layer.origin - selection.origin`。

范围工具直接接收图层坐标，按 `planeDPI / layerDPI` 缩放范围四边。原始蒙版尺寸必须与图层相同。工具先应用原始蒙版，再应用带偏移的投影选区 `RasterSelection`。两者的单元比例均为 `planeDPI / layerDPI`。调用期间应保持借用的蒙版只读。

两条路径在单元比例小于 1 时都跳过清理。否则 k 为比例的整数部分，O 为蒙版偏移，B 为报告矩形。下式使用半开矩形，除法向零截断。

```text
delta = -k * O
request = trunc0_edges(B * (layerDPI / planeDPI)) + O
extend request by 1 on the right and bottom
Q = intersect(request, trunc0_edges((targetPage - delta) / k))
```

对 Q 中位于蒙版页面内的每个零位 (u, v)，从 `delta + k*(u,v)` 开始清除 k × k 单元，范围限于分量和目标。k = 2 且偏移为零时，位 (1, 2) 清除第 2–3 列、第 4–5 行，行列从零开始。页面内缺失的蒙版图块读作零，页面外的点仍属于分量。处理函数检查 `delta + k*Q` 触及的整个分量图块并删除空块，即使位图只覆盖部分请求范围。

### 决定邻色投票结果

Opaque 使用对应位深的初始值。1 位时，Transparent 写 1，ExactColor 翻转种子位。其他替换按行遍历剩余分量点，依次检查左、右、上、下。每条通向分量外的邻接边贡献一票，同一邻点可以多次投票。没有票时跳过填充。所有键都不合格时使用初始值。

票数最多者胜出。平票时优先无符号键值最小者。键从低位到高位依次存储 R、G、B、A。字节通道要求 alpha 非零。16 位通道要求绿色的高字节非零，因此透明色也可能胜出。字节图像中，纯红与纯蓝各获两张不透明票时选择红色。16 位通道中，这两种纯色的绿色分量均为零，都无法通过检查。RGBA32 上的模式 5 使用 ExactColor 时，投票前会清零白色邻点的 alpha。

低位深输出用整数除法计算 `gray=(R+4*G+2*B)/7`。2 位时，alpha 小于 128 写 0，否则 gray ≥ 127 写 2，更暗时写 3。8 位写 `((255-gray)*(alpha+1)) >> 8`。16 位先存 alpha 再存灰度。24 位存 BGR。RGBA64 保留全部四个 16 位通道。

## 判断工具修改是否记录历史

`changed_pixels` 统计最终原始样本差异，包括新获得不透明白色存储的 RGB24 样本。`changed` 取决于该计数。`storage_changed` 表示有新增图块。即使写入相同值，填充仍可置位 `performed`。探测也可能在 `performed` 为假时创建图块。

[文档工具方法](../../../src/document/document.cpp)为每个参与平面绑定裁剪后的工作矩形，包括空交集。只要任一平面报告 `performed`，全部绑定平面就会进入同一条历史。否则成功操作仍可提交图块、置位脏标志并推进 `state_generation`，同时保留撤销和重做。返回的脏矩形先将各平面的影响范围映射回图层，右边和下边各加一再合并，最后向四边再扩一像素。没有填充时，脏矩形保留请求范围。

可查阅[分量与投票示例](../../../tests/filter_dust_contracts.cpp)、[工具蒙版](../../../tests/filter_dust_tool_contracts.cpp)、[文档目标](../../../tests/filter_dust_document_contracts.cpp)、[预览提交](../../../tests/filter_dust_preview_contracts.cpp)和[区域回放](../../../tests/filter_dust_history_contracts.cpp)。
