# 剪贴板与浮动选区

[English](../../reference/floating-selection.md) · [文档索引](../README.zh.md)

要复制整个作画层或组，在**图层**面板勾选目标，选择**编辑 > 复制**。即使关闭了无选区时使用整张画布的选项，勾选后也能直接复制。要复制或剪切局部内容，先建立[选区](selections.zh.md)。切到目标画稿后，再选择粘贴命令。

## 选择粘贴位置

| 命令 | STAR 的处理方式 |
| --- | --- |
| **粘贴为新图层或平面** | 添加独立的图层。如果只复制了一个矢量主线或色描线平面，并且当前作画层或修正层与源层类型相同，则可以在当前图层上新增平面。执行后清除面板勾选。 |
| **粘贴到当前平面** | 写入当前图层的当前平面，超出目标的部分会裁掉。请先显示并解锁图层和平面，同时检查所属组的锁定状态和透明度锁定。 |
| **转换后粘贴** | 在对话框中为目标命名，选择兼容的新图层或新平面。STAR 检查当前画稿是否仍然有效，在副本上转换并完成粘贴后才替换画稿。 |
| **文件 > 从剪贴板新建单张** | 新建独立图片。如果系统剪贴板版本仍与 STAR 复制时一致，STAR 就把复制的内容合成为与捕获框等大的 32 位图片。否则从系统剪贴板读取图片。 |

前两条命令调用 `Document::paste_settled`，或通过同一套历史事务提交已准备的作画平面。新建对象、调整选区和写回内容合并为一次撤销。例如，在矢量作画层复制部分主线，粘贴为新图层或平面时，兼容的当前作画层会多出一个同级平面。撤销即可移除该平面。要让复制的线条使用已有色描线的线色，可先选中该色描线平面，再粘贴到当前平面。

画稿的粘贴命令读取 STAR 保存的副本。在其他应用中复制图片不会替换这个副本。打开律表时，剪切、复制和粘贴针对单元格，使用独立的剪贴板。

## 移动或变换画稿

在变换工具里选**选区内**或**整个画布**，再选移动选中内容、缩放或旋转。移动图层或选区时，预览直接吸附到整数画布像素。全部目标都是 8× 作画平面时，吸附到八分之一像素。混选时使用整数像素。松手后保留预览位置。方向键只沿对应的轴向前吸附，对齐后每按一次移动一个画布像素。缩放和旋转围绕中心进行。两个翻转按钮分别左右或上下翻转。选择**仅移动选区边界**可单独挪动边界。

需要先调整预览再提交时，选择**编辑 > 自由变换**。

1. 拖动框内区域移动内容，拖动手柄等比缩放，拖动十字改变中心点。
2. 开启**调控制点**后，拖动角点调整透视，拖动边中点移动整条边。保持变换框为凸四边形。**只调框**可以在画稿不动的情况下调整控制框。蓝色旋转控件转动内容，橙色控件转动框。
3. 按回车应用，按 Escape 取消。画稿、选区或目标变化可能使预览失效。此时请在目标画稿上重新打开自由变换。

STAR 在后台任务中根据快照准备自由变换预览，应用前复核画稿标识、选区版本和目标。面板没有勾选项时，使用当前平面及与它同时标记的合格同级平面。有勾选项时，按[勾选的画稿内容](layers.zh.md)确定目标。支持与文档 DPI 相同的可编辑光栅平面、符合条件的线条位图和 DGA 作画线。整幅画布变换保留已有选区，局部变换会让选区随内容移动。

光栅平面上已有选区且面板没有勾选项时，普通变换在文档副本上使用下文的浮动光栅变换会话。STAR 仅在变换成功后才换入该副本。已勾选的画稿、整幅画布和矢量作画直接走[画稿变换](../../../src/studio/project/transform_art.cpp)。

## 在内存中保留可编辑副本

[剪贴板 API](../../../include/retas/clipboard.hpp) 分别使用导出的 `SelectionCopyPacket` 和活动的 [`FloatingSelection`](../../../include/retas/floating.hpp)。复制包独立持有克隆的图层和光栅图块，记录捕获矩形（`capture_frame`）、内容边界（`tight_bounds`）和可选的源对象标识。活动浮动选区还记录位移 `delta`、本地来源映射或显式目标。浮动图像在写回前就会影响 `Document::modified()`。

已有 `retas::Document& doc` 且目标是可编辑的光栅平面时，以下示例将当前选区复制成一个包，再通过一次可撤销的粘贴将它写入当前平面。

```cpp
#include <retas/clipboard.hpp>
#include <retas/floating.hpp>

void paste_on_current_plane(retas::Document& doc) {
    const auto packet = doc.copy_selection();
    if (packet && packet->layers && !packet->layers->empty() && doc.data.active_plane()) {
        const auto layer = static_cast<std::size_t>(doc.data.current_layer);
        const auto plane = static_cast<std::size_t>(doc.data.layers.at(layer).current_plane);
        const retas::FloatingTarget target{layer, plane};
        doc.paste_settled(*packet, "Paste", &target);
    }
}
```

返回空指针表示复制不可用。返回的包没有图层，表示命令找不到可传输的内容。复制保留源像素，不增加画稿历史。复制已有浮动内容时，会克隆所有子平面，保留初始捕获框，省略当前位移。剪切活动浮动图像时，导出后将其移除，不写回画稿。

### 判断哪些平面参与复制

处理较大的普通矢量平面时，[剪贴板工作线程](../../../src/studio/app/drawing_clipboard.cpp)读取独立快照，利用笔迹索引收集选区附近相连的线条，按选区边界切分。剪切时先准备剪贴板副本和剩余画稿，两者准备好后再一起提交。窗口线程会重新核对镜头、画张修订、图层、平面和选区。目标变化后会舍弃结果。紧随其后的粘贴会等待前一个剪贴板操作结束。

复制完整作画层时，[画稿剪贴板](../../../src/document/selection/clipboard_stack.cpp)保留原矢量数据和勾选的组结构。只复制平面时，沿线条引用提取对应的曲线、顶点和宽度记录。向已有笔迹的图层添加平面时，STAR 为新记录分配独立编号，并同步更新素材笔迹的引用。粘贴图层和组时分配新的标识，内部蒙版链接随之更新。未随同复制的本地蒙版来源会保留已经生成的蒙版像素。

复制局部选区时，默认路径先统计已选图层，再检查显隐和可操作性。只有一个已选图层时，复制已选且可见的平面。有多个已选图层时，符合条件的图层中所有可见平面都可能参与。STAR 用 `SelectionCopyOptions::explicit_planes` 将勾选范围限定在已标记的平面。`current_plane_only` 进一步限制来源。非空文字需要 `text_fonts` 字体后端。

复制整个光栅平面会保留物理图块和透明像素的 RGB。局部复制 32 位模式 5 的平面时，白色变为透明。64 位路径保留原有的 16 位 alpha。对于二值彩色层（`0x11000800`），若 `copy_paint_and_line` 非零且首个主线平面（`0x11110002`）可见、未选中，则会先将主线合成到复制的颜色平面（`0x12100001`），再去白并应用蒙版。alpha 为 128 的黑色覆盖 alpha 为 128 的白色，得到 RGBA `(85,85,85,192)`。STAR 复制勾选的画稿内容时会关闭该合成。

## 在代码中控制捕获和写回

调用 `begin_floating_selection_move` 捕获选区，用 `move_floating_selection(dx, dy)` 同步移动图像和选区，最后调用 `finalize_floating_selection` 写回。新捕获依次记录旧选区、按图层和平面顺序排列的源编辑，以及存在时的浮动图像。撤销时按相反顺序回放。移动已有浮动图像时共享其不可变数据。

光栅捕获按 `trunc((edge + selectionOrigin - layerOrigin) * planeDPI / layerDPI)` 映射每条边。平面 DPI 较高时按整数倍复制蒙版。低于图层 DPI 时，可能只复制矩形而不按蒙版切除源内容。写回使用图层原点和位移，子平面位置不会再叠加一次偏移。

矢量捕获传递几何、引用和材质。对于矢量彩色层，即使转换后没有得到浮动内容，`FloatingCapture::paint_source_history` 也可能存在记录。其 `layer` 是源快照中的图层索引。可选的 `raw_damage` 使用图层局部坐标，单位为 1/16 像素。没有矩形表示整层，有值但全零的矩形在绑定历史时向四边各扩 16 个单位。只捕获线条时，选区标志 `0x1` 按空间范围截取线段。否则，`0x10` 置位时只取标记段，清零时取包含标记的整条线。

### 导入复制包并选择其中的内容

`paste_clipboard` 接受显式的同文档标志。写回时，它可以按运行时标识找到原图层和平面、复用兼容目标，或创建新对象。`prepare_plain_paste` 按外部副本导入，重置位移。捕获框越出页面时，减去其左上角坐标来重新定位。图层 DPI 改为接收文档的 DPI。平面 DPI 改为 `oldPlaneDPI / firstSourceLayerDPI * targetDPI`。这里只修改分辨率标记，不会重采样像素和几何。

默认的 `PasteSelection::SourceFrame` 选择导入的矩形。`PasteSelection::Content` 在内容边界内扫描准备好的 32 位预览，保留存储的图像和载体尺寸。新蒙版的原点为零。

| `FloatingKind` | 选中的预览像素 |
| --- | --- |
| `General = 1`、`TargetedPaintMono = 3` | 合成预览中 8 位 alpha 非零的像素，包括不透明白色。 |
| `PaintMono = 2` | 颜色或线条任一预览中，8 位 alpha 非零且 RGB 不是白色的像素。 |

类型 2 要求来源只有一个二值彩色层，最多两个平面，且没有普通光栅平面，接收文档中也要有二值彩色层。指定该层的颜色平面为目标时得到类型 3。64 位来源需要留意字节测试，alpha `0x00ff` 会变成零，`0x0100` 会变成一。按内容选取的结果为空时，记录选区历史，清除选区，不创建新的浮动图像。只有结果非空时才调用预览校验函数。校验函数应只读，文档及借用的存储需要串行访问。

## 执行浮动光栅变换

`Document::begin_floating_transform` 支持来源绑定互不重复的本地 General 内容，要求可编辑的 32 位或 64 位光栅平面、与文档一致的 DPI、不透明度 100 和模式 1。会话由文档持有。保存、回放历史或执行其他编辑前，请先结束会话。

| 开始结果 | 调用方的处理 |
| --- | --- |
| `Started` | 预览并提交各步操作，再确认或取消会话。 |
| `NoSelection` | 开始新捕获前先提供活动选区或相应的矢量指示。 |
| `Unsupported` | 检查来源、目标绑定、位深、DPI 和材质模式。 |
| `NoUsablePayload` | 保存前检查文档。新捕获可能在发现渲染预览没有可用图块之前，已切除源像素或刷新指示。此时没有活动会话，也不会新增撤销项。 |

`FloatingTransformPacket` 保存四个角点、中心点、角度和缩放越过轴线的标志（水平 `0x10`，垂直 `0x20`）。预览更新几何，提交单步操作时记录缩放或旋转。调整位置只改变位移或中心点，不追加记录。连续缩放可以合并到最终边界。每个旋转包使用相对角度，单步提交时传入自上次缩放或翻转以来的累计度数。旋转采样将正弦和余弦按 4096 的比例量化。

`preview_raster()` 返回独立的合成预览。`transformed_plane(layer, plane)` 返回单步提交后、写回之前的结果，包含完整的 16 位通道值。普通写回会将采样的高字节乘以 257，因此最终的 64 位像素可能不同。确认会把源编辑、选区、图层扩边和目标写入合并为一组。取消会恢复先前的选区、浮动图像和已绑定的源区域，不追加历史。

[命令适配器](../../../src/tools/transform_command.cpp)提供 `transform-scale`（40084）、`transform-rotate`（40085）、`transform-reverse-horizontal`（40087）和 `transform-reverse-vertical`（40082）。存在活动选区或矢量指示，且当前平面可用并处于模式 4 以外的模式时，查询返回 1，否则返回 2。命令被识别但未启动会话时也可能返回 `handled = true`。单独执行翻转会立即确认。在已有会话中切换模式或翻转，会丢弃尚未提交的几何，使用上次提交的边界和中心点。

对于符合条件的光栅 CEL，[命令行工具](../../../src/cli/process.cpp)按顺序接受缩放、旋转和翻转步骤。缩放系数须为有限正数，角度须为带符号的 32 位整数。单独的翻转命令不接受额外步骤。

```sh
paintman_process input.cel scaled.cel transform-scale --selection 1 1 2 2 --transform-scale 2 2 1 1
paintman_process input.cel flipped.cel transform-reverse-horizontal --selection-all
```

## 源码与测试

- [画稿命令](../../../src/studio/app/drawing_tools.cpp)、[转换对话框](../../../src/studio/app/paper_actions.cpp)、[变换控件](../../../src/studio/app/selection_ui.cpp)、[自由变换](../../../src/studio/app/free_transform.cpp)和[工作区测试](../../../tests/studio/workbench.cpp)。
- [复制](../../../src/document/selection/selection_copy.cpp)、[导入](../../../src/document/selection/clipboard.cpp)、[内容蒙版](../../../src/canvas/preview.cpp)、[剪贴板测试](../../../tests/selection_clipboard_workflow_contracts.cpp)、[彩色层复制测试](../../../tests/selection_copy_paint_contracts.cpp)和[粘贴测试](../../../tests/paste_content_contracts.cpp)。
- [文档命令](../../../src/document/document.cpp)、[彩色层捕获测试](../../../tests/floating_paint_capture_contracts.cpp)、[光栅变换](../../../src/tools/floating_transform.cpp)、[会话测试](../../../tests/floating_transform_contracts.cpp)和[命令测试](../../../tests/transform_command_contracts.cpp)。
