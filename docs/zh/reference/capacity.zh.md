# 检查图像尺寸、内存和计算量

[English](../../reference/capacity.md) · [文档索引](../README.zh.md)

一张宽 20,000 像素的空白页可以不分配任何图块。只裁一小块图时，如果工具需要处理完整来源，也可能用到很大的缓冲。排查时分别看逻辑尺寸、存储空间和操作所需的计算量。

## 选择合适的上限

[`retas::capacity`](../../../include/retas/capacity.hpp) 给出了内核可以表示的数值范围。每条命令还会检查输入格式和参数取值。例如，[图像尺寸命令](canvas-geometry.zh.md)能接受的尺寸就比文档坐标的表示范围小。

| 常量 | 上限 | 计算对象 |
| --- | --- | --- |
| `extent` | `INT32_MAX / 16` | 坐标按有符号的 1/16 像素存储时，单边的像素数 |
| `pixels` | `bytes / sizeof(std::uint64_t)` | 按每个采样点八字节检查的图面逻辑像素数 |
| `bytes` | `PTRDIFF_MAX` | 连续存储的字节偏移和大小 |
| `counter` | `UINT64_MAX` | 累计工作量，包括多次访问同一像素 |
| `count` | `INT32_MAX` | 有符号记录数 |
| `section` | `UINT32_MAX` | 以 32 位长度记录的文件段大小 |

乘法前先检查剩余容量。下面的例子只计算 32 位光栅图块的像素数据。实际调整尺寸时还要计入光栅对象和每个图块的管理开销。

```cpp
#include <retas/capacity.hpp>
#include <cstdint>

constexpr bool fits(std::uint64_t used, std::uint64_t count, std::uint64_t bytes_each) {
    constexpr auto limit = retas::capacity::bytes;
    return used <= limit && (count == 0 || bytes_each <= (limit - used) / count);
}

constexpr auto tile = 256u * 256u * 4u;
static_assert(fits(retas::capacity::bytes - tile, 1, tile));
static_assert(!fits(retas::capacity::bytes - tile, 2, tile));
```

调用方可以给出更小的预算。算术检查通过后，分配器仍可能无法提供所需内存。读文件时还应核对剩余字节数和字段宽度。记录数能存入整数，也可能超过剩余数据能容纳的条数。见 [CEL 和 DGA 文件](file-io.zh.md)和[律表](exposure-sheets.zh.md)。

## 估算一次重采样

256 × 1 的一行能放进一块 256 × 256 的图块。扩到 257 × 1 就需要两块。每像素 32 位时，两块完整缓冲合计 512 KiB。[重采样](resampling.zh.md)会检查按整块补齐的目标容量，即使选取范围完全落在源图外、输出仍是空的稀疏图。对 8× 线稿平面，相同页面范围在两个方向的采样数都乘以八。换算字节时用该平面自身的位深。

计算量取决于采样规则。用面积采样把 4 × 1 缩放到 1 × 4，每个输出像素访问四个输入像素，再写一次结果，总计 20 次。多个平面共用计数器时，要从之前各平面用完后剩下的额度里扣除这 20 次。

## 定位失败原因

- 目标裁切、整块存储和重复采样的例子见[光栅测试](../../../tests/resolution_raster_contracts.cpp)。1 位平面的坐标映射还会检查有符号乘法。把宽 65,536 的一行缩到 32,768，即使占用内存很少也会触发该计算的溢出检查。
- 尺寸或 DPI 换算失败时，见[文档测试](../../../tests/document_resolution_contracts.cpp)。准备工作在副本上完成。出错时画稿、撤销栈和重做栈保持原样，可以修正参数再试。
- 如果画稿能正常打开，但内存占用不断增加，见[工作台的内存开销](../architecture.zh.md#代价与失败处理)。预览预算控制的是缓存图像。回收图像后，文档、撤销记录、保存快照和 GPU 资源可能仍在使用。
