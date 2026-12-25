# 在平面间移动选区或切换配对平面的显示

[English](../../reference/plane-commands.md) · [文档索引](../README.zh.md)

CEL 上色图层的线平面和色平面共用一张纸。`move-plane` 用于转移选区内的光栅内容，`gray-view` 用于显示或隐藏与当前平面配对的另一平面。要操作整张纸，见[画布尺寸和裁切](canvas-geometry.zh.md)。

## 看懂命令结果

[构建命令行工具](../command-line.zh.md)后，在仓库根目录运行下面的例子。空白样本没有匹配的上色图层，两条命令仍会各写出一个文件。用它可以检查批处理脚本遇到缺少所需平面的画张时如何处理。

```sh
p=build/core/paintman_process
src=tests/fixtures/blank_001.cel
out=$(mktemp -d)
"$p" "$src" "$out/transfer.cel" move-plane --selection-all
"$p" "$src" "$out/visibility.cel" gray-view
```

第一条返回 `handled=true` 和 `performed=false`。第二条返回 `query_state=2` 和 `token=0`。要在上色图层里试用局部转移，换成相应的文件，用 `--selection 10 20 30 40` 指定左上角在 (10, 20)、大小为 30 × 40 的矩形。

## 移动选区内的像素

[`can_move_plane`](../../../include/retas/move_plane.hpp) 检查**当前图层**。需要有选区，当前图层是已解码的二值或渐变上色层（`0x11000800` 或 `0x11001000`），当前平面也已解码且不是基础光栅平面。目标平面由 [`Document::move_plane`](../../../src/tools/move_plane.cpp) 在执行时确定。

命令先落下普通浮动内容，清掉矢量指示标记，再按存储顺序找**第一个**匹配的上色图层。在该层参与转移的平面中，当前平面提供像素，其余平面中最后一个接收像素。`performed` 为真时，C++ 调用方可在 `MovePlaneOutcome` 中查看 `layer`、`source_plane` 和 `destination_plane`。命令行通过 `raster_items` 报告参与转移的平面数。找不到匹配层、选区已清空或交集为空时，之前落下的浮动内容仍会保留。找到了匹配层却缺少来源或目标平面时，命令报错。

| 选区 | 转移方式 |
| --- | --- |
| 整个平面 | 两块临时缓冲的宽、高、位深一致时复制图块。即使因不匹配跳过复制，仍会清空来源缓冲。选用此方式前请核对这三项。 |
| 矩形 | 将选区平移“选区原点减图层位置”的距离，裁到层内，按来源平面与图层的 DPI 比例换算边界。复制时按需转换位深，再清空来源矩形。 |
| 文档接口的[位图蒙版](selections.zh.md) | 目标缓冲保留蒙版覆盖的部分，来源保留其余部分。蒙版尺寸和 DPI 决定各平面采样的位置。 |

局部转移时，如果来源用模式 5，命令会把 32 位目标缓冲里的白色转成透明。写回时，命令把转移区域合成到原目标平面。边界经过图层坐标换算和取整后，可能向外多出一个像素。

转移完成会将文档标为已修改。所有参与转移的光栅平面共用一条撤销记录。撤销范围取原始选区边界加上选区原点，再分别裁到各平面。DPI 不同时，该范围可能和实际写入范围不同。浮动内容落下单独记一次撤销。准备阶段出错或取消时，当前文档保持原样。见[转移用例](../../../tests/move_plane_contracts.cpp)。

## 显示或隐藏配对平面

`GrayView` 只改显隐标记，像素保留原色。[查询函数](../../../include/retas/gray_view.hpp)在第一个渐变上色层中查找首个线平面（`0x11110001`）和色平面（`0x12100001`）。当前是线平面时切换色平面，反之亦然。当前是其他平面时优先找线平面，其次找色平面。如果当前平面和某个配对平面都缺失，两者按相等处理。目标缺失或尚未解码时，命令不可用。

```cpp
#include <retas/gray_view.hpp>

bool toggle_companion(retas::Document& doc) {
    const auto choice = retas::query_gray_view(doc.data);
    return doc.execute_gray_view(choice.token);
}
```

| 查询状态 | 线平面指令 | 色平面指令 | `common.flags[1]` 新值 |
| --- | --- | --- | --- |
| 1，已隐藏 | `0x101` | `0x102` | `0x100` |
| 5，已显示 | `0x201` | `0x202` | `0` |
| 2，不可用 | `0` | `0` | 不变 |

[执行函数](../../../src/canvas/gray_view.cpp)按指令查找目标。查询后切换当前平面，指令仍指向原来的平面类型。写入会推进文档代数，返回值表示标记是否变化。命令保留撤销栈和文档的修改标记，要持久保留显隐状态请显式保存。[GrayView 测试](../../../tests/gray_view_contracts.cpp)覆盖缓存指令、绘制和保存重开。
