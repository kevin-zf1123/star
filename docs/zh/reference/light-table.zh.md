# 在透光台上对位画稿

[English](../../reference/light-table.md) · [文档索引](../README.zh.md)

打开 STAR 的「透光台面板」，把胶片缩略图拖到「本张透光台」，供当前画稿参考。要在切换画稿时继续使用，拖到「通用透光台」。面板也提供「登记所选」和「外部参考」。移动参考图只改变工程的观看设置，源画稿和曝光保持原样。

## 排列画稿

拖动行内缩略图即可排序或跨分区移动。「本张」行代表正在作画的纸面。把本张透光台中的参考放到这一行上方，参考就会覆盖画稿。放到下方则透过画稿查看。可调整「本张」行的可见性、不透明度或半色调来检查线条，不影响图层不透明度。「开关透光台」可以暂时隐藏参考，并保留登记内容。

- 「该张不透明度」调整一行，「全部不透明度」按比例调整所有已登记的参考。某行设为 60%，全局设为 50%，该行的实际不透明度就是 30%。彩色、单色、半色调、着色和正片叠底可逐行设置。
- 在当前曝光对应的动画稿上，「透原画」登记一次匹配的原画。「跟随原画」会随浏览位置更新匹配，再点一次即可停止。匹配缺失或不唯一时，[面板](../../../src/studio/app/light_table.cpp)会显示提示。把跟随行移到通用透光台后，它会变成固定参考。
- 「清空工程全部透光台」会清空通用和各张画稿的登记，并停止跟随。只要透光台修订号和画稿映射版本仍然匹配，「撤销清空透光台」就能恢复已保存的列表、本张位置和跟随状态。再次登记参考可能会让这次恢复失效。

可将一张画稿多次加入透光台，比较不同姿态，也可以把它放在本张的前后两侧。每一行可分别设置显隐、变换、不透明度、透色和乘算。调整位置时拖动已有行，移除单份参考时点该行的关闭按钮。

[工程模型](../../../src/studio/project/project.cpp)按画稿 ID 共用图像数据。[`ReferenceKey`](../../../include/retas/studio/project.hpp)还包含登记编号。修改、移动或移除某一行时，使用 `row.key()` 返回的键。只传画稿 ID 时返回第一项匹配结果。本张不能登记为自己的参考。[`WorkingSheet`](../../../include/retas/studio/project.hpp)记录本张上方有多少行本地参考。画布先取可见的本张参考，再取可见的通用参考。自动跟随与手动登记指向同一原画时，优先显示手动登记的参考。

[工程元数据](../../../src/studio/project/light_archive.cpp)把透光台保存在 `lightTable` 字段下。重开时按文件键查找工程内画稿。外部参考以固定版本随工程保存，不保留指向原工作站的链接。洋葱皮和翻页设置的临时预览不写入已保存的显示值。[会话测试](../../../tests/studio/session.cpp)在画稿 ID 变化后重开工程，比较登记和显示设置。

[CLIP 适配器](../../../src/studio/media/clip_light.cpp)在画布记录上读写整体可见性和不透明度，用 `Layer.LightTableInfo` 分别保存每一行。多次放入同一张外部参考时，共用一份嵌入图像。动画工程中，根节点保存通用透光台，对应的胶片节点保存本张透光台。[CLIP 测试](../../../tests/studio/clip.cpp)检查保存后顺序、本张位置和变换是否保留，以及异步保存期间发生的新编辑是否仍标记为待保存。

## 移动参考与中割对位

展开面板控件，左右拖动角度或倍率值，也可轻点输入数字。要精确对位，打开行内的「位置、旋转和缩放」，输入百分比倍率、角度或以像素为单位的 X/Y，按回车确认。勾选多张参考，再编辑其中一个已勾选的行，即可一起调整。编辑未勾选的行时，只改这一张。调整组内角度或倍率时，支点是正在编辑的参考图经过变换后的中心。修改 X/Y 时，组内各张移动相同的距离。

「透光台变换」在可见工作区显示控制框。拖动框内可平移，拖动圆周可旋转。开启「圆周缩放」后，拖动圆周可缩放。拖十字或启用「只调框」可单独移动控制框。[参考移动实时生效](../../../src/studio/app/free_transform.cpp)，关闭控制框或失去指针捕获时保留最后的位置。复原操作会重置目标组的位置、角度、倍率、变形和两个方向的翻转。

勾选两张原画，选择「中割对位」。在四点对位中，按相同顺序在每张画稿上标出两个不同的点。取正中间时填 `1/2`。如果第二张的两个标记点都向右偏 12 像素、向下偏 8 像素，那么第一张会移动 (6, 4)，第二张会移动 (-6, -4)。[对位对话框](../../../src/studio/app/alignment.cpp)接受 0 到 1 的分数，分母为 1–10,000。应用时会把尚未登记的参考加入本张透光台。

[对位算法](../../../src/studio/render/alignment.cpp)用复数映射表示旋转、等比缩放和平移。两组有序标记点为 `a,b` 和 `c,d` 时，计算 `q = (d-c)/(b-a)` 和 `T(z) = q*z + c - q*a`，再分别把分数次幂 `T^t` 和 `T^(t-1)` 应用到两张画稿。纯平移时直接按比例分配位移。根据已有位置对位时，先把两张画稿的变换换算到以纸面中心为基准的统一物理单位。[工程测试](../../../tests/studio/project.cpp)覆盖中点位移、两端位置、旋转和标记点重合。

## 合成 STAR 画布

[`Reference::matrix()`](../../../include/retas/studio/project.hpp)先应用 `warp`，再应用位置变换 `(a*u - b*v + x, b*u + a*v + y)`。倍率为 `hypot(a,b)`，角度为 `atan2(b,a)`。`Project::configure_references` 会在修改整组前检查行是否存在、登记键是否重复、不透明度和色值是否合法、矩阵能否求逆。实时变换每次更新时会检查工程、当前画稿和透光台修订号。

[画布](../../../src/studio/app/canvas.cpp)通过 [`ReferenceView`](../../../include/retas/studio/render.hpp) 借用缓存像素。在 `layer_references` 返回前，调用方须保持这些像素有效。[合成器](../../../src/studio/render/service.cpp)把目标像素中心反向映射到源图，在源坐标中应用翻转，再根据质量选项使用最近邻或双线性采样。先由前向后合成下方参考，再逆序绘制「本张」上方的参考。正片叠底单独处理。[工作台测试](../../../tests/studio/workbench.cpp)覆盖拖放缩略图、着色、镜像变换、清空和恢复。

## 使用兼容接口准备 CEL 参考源

使用 [`retas/light_table.hpp`](../../../include/retas/light_table.hpp) 从已解码的 CEL 生成 CPU 参考图。下面的函数按文档尺寸准备源图，使用平台字体，直接重绘的矢量采用 2 倍采样，最后以 50% 的行不透明度渲染指定区域。

```cpp
#include <retas/light_table.hpp>

retas::PreviewImage reference_patch(const retas::DocumentData& data, retas::Rect region) {
    retas::LightTableRow row;
    row.id = 1;
    row.source = std::make_shared<const retas::Raster>(retas::prepare_light_table_source(
        data, retas::LightTableSourceMode::All, retas::LightTableTextFonts::Platform,
        retas::LightTableVectorQuality::AA2, {}));
    row.options.effective_opacity_percent = 50;
    retas::LightTableScene scene(std::span(&row, 1));
    return scene.render(region);
}
```

[`prepare_light_table_source`](../../../src/canvas/light_table.cpp)使用私有文档副本和透明白的 32 位页面。简短重载默认使用 `None` 和 `Normal1`。需要私有[文字蒙版](text.zh.md)和下文的矢量路径时请选择 `Platform`。使用 `AA2` 必须显式选择 `Platform`。隐藏、被过滤或为空的文字不会初始化字体。准备源图时遍历完整的可见图层栈，包括模式 2 和 4 下方的图层，不填纸张背景。

| 源模式 | 可见性与直接复制 |
| --- | --- |
| `All` | 使用原有可见性。只有一个参与计数的可见图层且该层只存有一个平面时启用直接复制。隐藏平面仍计入平面数。[图层计数](../../../src/canvas/preview.cpp)排除 Adjust、Frame、Ruler 等辅助类型，计入 Shape。 |
| `OnlyLine` | 选择带 `0x01000000` 位的图层和带 `0x00010000` 位的平面，替换原有可见性。最后一个匹配图层恰有一个匹配平面时启用直接复制。 |
| `OnlyPaint` | 图层位相同，平面位为 `0x02000000`。任一匹配图层恰有一个匹配平面即可启用直接复制。 |

没有材质图层时，两种过滤模式都回到 `All`。带材质位的图层使用 100% 浓度。直接复制保留合成后的通道值。其他情况由 `light_table_straight` 将带白底的半透明通道恢复为直通 RGB。先算 `r = 1.0 / A`，再算 `m = ((255 - C) * 255) * r`，最后将 `max(0, 255 - m)` 向零截断。保留 binary64 的倒数步骤后，通道值 185、alpha 为 75 的结果是 16。alpha 为 0 或 255 时通道值保持原样。

## 换算矢量坐标和不透明度

[Line、Vert-Line 和 Temp](../../../tests/line_reference_dpi_contracts.cpp) 以及 [Paint 和 Select](../../../tests/paint_reference_dpi_contracts.cpp) 都重绘到页面大小的 32 位光栅，即使父图层是 64 位也一样。父图层 DPI 为 `Do`，页面 DPI 为 `Dt` 时，先算 `S = (Do / Dt) * 16`，再算 `k = 1 / S`。以十六分之一像素存储的原始坐标乘以 `k`，X 方向平移量为 `(ownerX * 16) * k`，Y 同理。

渐变查询使用全局采样坐标。采样倍率为 `f` 时，先算 `step = 1 / (f * k)`，再取 `floor(sample * step)`。例如 140/144 DPI、1 倍采样时，X = 18 的查询坐标为 279。把求倒数的步骤简化成直接乘以 `S` 会得到 280。图层偏移非零时，纹理映射会先以固定的 1/16 缩放几何逆矩阵，再与材质逆矩阵相乘。[质量测试](../../../tests/light_table_quality_contracts.cpp)还展示了同一平面内两条线重叠的情况。1 倍采样可叠加两条线，2 倍采样则允许后一条线覆盖该平面上的采样值。

[Ruler 和 Shape](../../../tests/vector_reference_cache_dpi_contracts.cpp) 使用父图层的尺寸、位深和 DPI 准备缓存。DPI 不同时，在准备后跳过写入。DPI 相同时，设字节浓度为 `D = legacy_rt_mul_div(255, percent, 100)`，普通模式的 alpha 换算为 `(A8 * (D + 1)) >> 8` 或以宽整数计算的 `(A16 * (257 * D + 1)) >> 24`。在 50% 时，[位深用例](../../../tests/vector_reference_cache_depth_contracts.cpp)中 32,768 转为 63，128 转为 64。[父图层模式 2](../../../tests/vector_reference_opacity_contracts.cpp)只在该层强制不透明写入。源图准备完成后仍要应用行不透明度。隐藏的矢量数据和零浓度图层仍可能占用资源或触发校验错误。

## 采样 CPU 参考行和缓存

[CPU 场景](../../../src/canvas/light_table.cpp)将可读光栅统一为 32 位 BGRA。传入各行时，最前面的行排在第一位。提供上一场景后，如果 ID、几何尺寸、位深、DPI、颜色顺序和块指针都相同，就可以复用转换后的源图。准备场景与写入源图须串行执行，之后通过写时复制的光栅接口修改。直接写入保留的可变块指针会绕过快照隔离。

`light_table_matrix` 接受 5–1,600% 的缩放比例。该接口用变换后的四角确定取整后的包围矩形。每行用目标坐标减去包围矩形原点，直接读取原光栅。例如 3 × 2 的源图在 (4, 3) 放大到 200%，包围范围为 6 × 4，但 (7, 3) 已在源像素范围之外。`render_sparse` 按文档的 256 像素块裁剪返回的图块，并计算所有相交行的开销，包括空白区段。

[`preview_reference_behind`](../../../src/canvas/preview.cpp)将行的实际不透明度换算到以 256 为满值的范围。单色模式用整数除法计算暗度 `255 - (R + 4*G + 2*B)/7`。半色调模式把源通道和着色通道分别减半后相加。关闭「使重叠的图像透明」（`see_through`）时，映射过颜色的模式使用权重的平方，普通彩色模式直接使用权重。单独的 64 位行函数检查目标绿色通道的高字节，将源字节左移八位，关闭 `see_through` 时所有颜色模式都使用平方权重。`light_table_cache_behind` 在位深不同时仍按缓存的像素步长和行跨度前进。若访问会超出物理存储范围，函数会在返回修改结果前报错。[CPU 测试](../../../tests/light_table_render_contracts.cpp)包含具体的定位和混合位深样例。
