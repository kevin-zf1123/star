# 模糊与锐化光栅像素

[English](../../reference/filter-kernels.md) · [文档索引](../README.zh.md)

需要一像素邻域时用固定 3 × 3 预设。要按像素或毫米指定半径，用 GaussianBlur。要指定阈值和强度，用 UnsharpMask。三种[兼容处理](filter-application.zh.md)都可以读取选区外的邻点。若要保留可编辑的效果，使用 [STAR 滤镜栈](../spider-effects.zh.md)。

下面的例子单独检查高斯模糊的边缘处理。图像只有一个不透明黑色像素，四周按透明白色采样，半径为 2 时得到非预乘 RGBA (141, 141, 141, 112)。

```cpp
#include "retas/filters.hpp"

int main() {
    using namespace retas;
    Raster image(1, 1, 32);
    image.set_pixel(0, 0, Pixel::rgba8(0, 0, 0));
    GaussianBlurSettings blur{.size_px = 2, .use_millimeters = false};
    auto result = apply_filter(image, FilterKind::GaussianBlur, blur);
    return result.modified() && image.pixel(0, 0) == Pixel::rgba8(141, 141, 141, 112)
        ? 0 : 1;
}
```

## 选择固定预设

向 `Document::apply_fixed_convolution_filter` 传入滤镜种类，或在调用 `apply_filter` 时用 `std::monostate{}` 作参数。下表最后一列给出单个字节通道在中心值为 100、周围八个像素均为零时的中心输出。

| 种类 | 上行 | 中行 | 下行 | 除数 | 中心 |
| --- | --- | --- | --- | ---: | ---: |
| `SharpSoft` | 1, −12, 1 | −12, 144, −12 | 1, −12, 1 | 100 | 144 |
| `SharpHard` | 0, −1, 0 | −1, 6, −1 | 0, −1, 0 | 2 | 255 |
| `BlurSoft` | 0, 1, 0 | 1, 4, 1 | 0, 1, 0 | 8 | 50 |
| `BlurHard` | 1, 2, 1 | 2, 4, 2 | 1, 2, 1 | 16 | 25 |

将两个采样坐标分别限制到页面边缘。对原始样本的带符号乘积求和，除法向零截断，再将结果限制到 [0, 255] 或 [0, 65535]。[文档处理函数](../../../src/filters/filter_convolution_document.cpp)处理全部四个 RGBA 通道，包括隐藏的 RGB。模式 4 只处理 alpha，保留中心 RGB。[独立 RGBA 预设](../../../src/filters/filters.cpp)始终处理全部四个通道，即使已经设置 `coverage_only`。

文档处理函数先分配所有 RGBA 图块，再按选区写回结果。最终矩形为空或蒙版全零时，仍可返回 `Applied` 并记录历史。独立的区域接口将所选像素的差异合并到私有结果中。

[深度为 1、2、8、16 位](../../../src/filters/filter_convolution_low.cpp)时，原始字节与缺块均保持不变。RGB24 保留已有字节，若图块 (0, 0) 缺失就分配白块，范围为空也一样。所选样本的[第四字节访问](filter-color.zh.md)若越过物理图块，就拒绝操作。对于最初只有图块 (1, 1) 的 257 × 257 RGB24 光栅，选中像素 (256, 256) 后只有图块 (0, 0) 和 (1, 1) 存在。

## 计算高斯权重

`GaussianBlurSettings` 同时校验 `size_mm`（有限，0–1,000）和 `size_px`（整数，0–20,000）。在 `Document::apply_gaussian_filter` 中，像素半径保持原值。毫米半径按 `(rasterDPI * size_mm) * 0x1.42850a142850ap-5` 换算。在 150、300、600 dpi 下，1.27 mm 分别为 7.5、15、30 像素。独立 RGBA 接口使用 `size_mm * rasterDPI / 25.4`。半径非有限或超过 `INT_MAX/2 - 1` 时拒绝请求。

[两遍处理](../../../src/filters/filter_tools.cpp)把单侧采样范围限制到 127，指数中仍使用请求的半径 r。半径为零时只有中心样本。正半径按下式计算。

$$
s=\min(\lceil r\rceil,127),\qquad
w_i=255\exp(-\log(255)i^2/r^2),\qquad
D=255+\sum_{i=1}^{s}\lfloor 2w_i\rfloor .
$$

中心权重为 255，每侧的对称采样点使用 `unsigned(weight)`。每对采样点为除数贡献一次 `unsigned(2 * weight)`。半径为 2 时，存储的权重为 255、63、1，除数为 384，而对称展开后存储的权重之和为 383。

先纵向处理，包括横向处理所需的图外列。页面外使用透明白，保留完整除数。每一遍都把非预乘通道的加权和除以 D 并截断到整数。商达到 M−1 时提升到通道最大值 M。输出四个通道全零时跳过写入。模式 4 保留中心 RGB，只处理 alpha。蒙版限制最终的横向写入。

### 定位文档工作区

[高斯模糊文档驱动](../../../src/filters/filter_gaussian_document.cpp)使用选区位图的页面 A、所属图层原点 O、选区原点 C 和存储的选区矩形 B。几何换算使用平面与图层 Common 记录中的 DPI，缩放后的四边分别向零截断。

```text
page = trunc0_edges((A - O) * (planeDPI / layerDPI))
work = page                               for state 0
work = intersect(B + C - O, page)         for states 1–4
mask coordinate = pixel - (C - O)         for states 3 and 4
```

A = [0, 0, 100, 80)、O = (10, 20)、比例为 2 时，页面为 [−20, −40, 180, 120)。若 C = (30, 40)、B = [5, 6, 25, 26)，则工作区为 [25, 26, 45, 46)。无论蒙版 DPI 如何，像素 (25, 26) 都检查蒙版位 (5, 6)。状态 1–4 的交集为空时返回 `WorkerFailed`。状态 0 即使缩放后页面收缩为空也继续执行。

### 预测新增图块

将工作区向外取整到 256 的倍数，再向左、向上各扩展一个图块，最后裁到光栅，记结果为 F。文档处理先取整再裁剪。即使在 512 × 512 目标的 (512, 512) 处请求单个像素，也会触及图块 (1, 1)。独立[低位深处理函数](../../../src/filters/filter_gaussian_low.cpp)先裁剪工作区，交集为空时返回 `Unchanged`。独立 RGBA 接口只写入变化的输出，并可能清理空块。

下表以最初没有图块的 769 × 769 文档为例，工作区为 `Rect{768, 300, 1, 1}`，蒙版全零，F 为 [512, 0, 769, 512)。若页面宽度 W 不是 256 的整数倍，且 F 到达右边缘但没到页面底部，下表标注的尾块出现在 (W/256, F.bottom/256)，除法取整数。

| 位深 | 分配范围 | 示例图块坐标 |
| --- | --- | --- |
| 1、2 | F 内右边或下边不满整块的边缘图块，另加尾块 | (3,0)、(3,1)、(3,2) |
| 8 | F 内右边或下边不满整块的边缘图块 | (3,0)、(3,1) |
| 16、24、64 | F 内全部图块 | (2,0)、(3,0)、(2,1)、(3,1) |
| 32 | F 内全部图块，另加尾块 | (2,0)、(3,0)、(2,1)、(3,1)、(3,2) |

低于 RGBA 的深度不论半径或蒙版如何，均保留原字节和填充区。新建白色 RGB24 图块时，全部逻辑像素都计为已改变。新建全零块或透明块则可能只改变存储。

独立的范围工具 `apply_filter_tool(..., FilterToolKind::Blur, ...)` 处理可见的当前光栅以及符合条件的已标记兄弟平面，位深至少为 8。尺寸范围为 1–100 px 或 0.1–10 mm。工具直接把传入范围裁到各光栅。8、16、24 位下，非空范围可以报告 `performed`，同时保持存储原状。

## 设置反遮罩锐化阈值

`UnsharpMaskSettings` 的整像素半径 `range` 为 1–100，阈值 `contain` 为 0–255，百分比强度 `strength` 为 1–500。[处理函数](../../../src/filters/filter_unsharp.cpp)将方形邻域裁到页面，统计包括中心在内的 N 个像素。RGBA32 对每个 RGB 通道求和后除以 N。RGBA64 只用中心通道值除以 N。两种深度的阈值数值范围相同。

```text
d = center - trunc0(mean)
value = center - trunc0(d / 2)                 when abs(d) <= contain
value = center + trunc0(strength * d / 100)    otherwise
```

结果限制到通道范围，并保留 alpha，模式 4 和 5 也一样。字节值为 [104, 99, 104]、半径为 1、强度为 50 时，阈值 3 得到中心值 100，阈值 2 得到 98。若 3 × 3 图像的各像素都是 16 位 RGB (1000, 2000, 3000)，半径为 1、阈值为 0、强度为 50，则中心变为 (1444, 2889, 4333)，角点变为 (1375, 2750, 4125)。

低于 RGBA 的深度保留内容。范围非空时，所有深度都在检查蒙版位之前分配图块 (0, 0)。RGBA 还保留包含选中中心点的图块。仅作为邻点读取的图块可以保持缺失。文档处理函数在选区矩形检查失败时也保留入口分配。独立接口的范围裁剪后为空时直接返回。

相关测试覆盖[固定卷积](../../../tests/filter_convolution_document_contracts.cpp)、[低位深预设](../../../tests/filter_convolution_low_contracts.cpp)、[高斯几何](../../../tests/filter_gaussian_document_contracts.cpp)、[低位深高斯](../../../tests/filter_gaussian_low_contracts.cpp)、[范围工具](../../../tests/filter_tool_contracts.cpp)和[反遮罩锐化算术](../../../tests/filter_unsharp_contracts.cpp)。
