# STAR 文档

[English](../README.md)

[构建与运行](../../README.md) · [工作台指南](studio.zh.md) · [命令行](command-line.zh.md) · [扩展 SDK](../../sdk/README.md) · [验证指南](verification.zh.md) · [界面设计](interface.zh.md)

## 从这里开始

- **画一张。** 打开[示例工程](studio.zh.md#试画)，[选择工具](studio.zh.md#调整工具或另存副本)，试用 [Stylos 钢笔](stylos-vector-pen.zh.md)。要导入笔刷，见[笔迹几何与材质](brush-geometry.zh.md)。
- **排一张卡。** [新建工程](studio.zh.md#建卡打开与保存)，[选择要修改的时间轴](studio.zh.md#选择要修改的时间轴)，[编组轨道](studio.zh.md#编组轨道与设置摄影)，再做[动检](studio.zh.md#律表与动检)。
- **保存或交付。** 要保留可编辑的效果，见 [Spider 单张](spider-effects.zh.md)。交付图片、分层文件、动画或律表时，先选[导出格式](exports.zh.md)。
- **修改编辑器。** 先看[工作区设计](workspace-design.zh.md)，了解哪些状态跟随当前画张。文档归属、渲染和后台写入见[工程架构](architecture.zh.md)。

下面按操作列出相关的 C++ 接口、文件格式和命令行工具。兼容命令和 STAR 工具的选区、撤销规则可能不同，请按实际入口查阅。实现以英文文档为准，各页开头可切换到英文。

## 工作台和输入

| 主题 | 可以查到 |
| --- | --- |
| [命令和面板输入](reference/workbench.zh.md) | 从菜单追到处理函数，检查焦点，复现贴边面板交互。 |
| [环境设置与预设](reference/preferences.zh.md) | 只在本次会话生效，或读写原生 PFF 偏好设置。 |
| [图层、组和平面](reference/layers.zh.md) | 新建、勾选、移动、复制、转换与合并。 |
| [透光台](reference/light-table.zh.md) | 摆放画张，联动调整参考，核对叠放顺序。 |
| [色指定表与颜色替换](reference/color.zh.md) | 跨张找色，复用 SRC 规则。 |
| [文字与标注](reference/text.zh.md) | 编辑文字，准备字体，核对分辨率和位置差异。 |

## 建卡与交付

| 主题 | 可以查到 |
| --- | --- |
| [工程目录与压缩包](reference/cut-folders.zh.md) | 建卡，定位律表、原动画目录和根目录参考图。 |
| [画张登记与工程信息](reference/cut-metadata.zh.md) | 读取 MN6、CF6、MNG 记录与内嵌缩略图。 |
| [律表](reference/exposure-sheets.zh.md) | 修改 SXF 曝光，跟踪延续帧，对照 CSV 和 TSF。 |
| [CEL 和 DGA 文件](reference/file-io.zh.md) | 检查图层，对比原样复制与规范保存，恢复像素。 |
| [单张输出](reference/image-output.zh.md) | 选择 PNG、EPS、SWF 所用的光栅或矢量输出方式。 |
| [动检、声音与分页输出](reference/playback-and-output.zh.md) | 播放律表或连续帧，关联声音，导出律表分页图或影片。 |
| [打印](reference/printing.zh.md) | 设定边距，选择图层，绘制画框标记。 |
| [批处理](reference/batch-processing.zh.md) | 设置步骤，检查文件列表、编号与覆盖方式。 |

## 作画、选区与尺寸

| 主题 | 可以查到 |
| --- | --- |
| [直线、曲线与图形](reference/drawing-tools.zh.md) | 放置控制点，闭合路径，选择输出处理。 |
| [光栅笔迹](reference/raster-strokes.zh.md) | 校准数位笔、调整笔尖间距或仿制图块。 |
| [填充与渐变](reference/fill-and-gradients.zh.md) | 选择参考对象，处理缝隙，控制渐变色标。 |
| [选区蒙版](reference/selections.zh.md) | 合并选区，扩张边界，按颜色选择。 |
| [剪贴板与变换](reference/floating-selection.zh.md) | 复制、移动、落下或取消浮动内容。 |
| [线平面与色平面](reference/plane-commands.zh.md) | 在平面间转移选中像素或切换配对平面的显示。 |
| [画布尺寸](reference/canvas-geometry.zh.md) | 选择修改边界、裁切、旋转或改变分辨率。 |
| [重采样](reference/resampling.zh.md) | 换算不同 DPI 的采样位置，包括 8× 作画平面。 |
| [画框与用纸](reference/frames-and-guides.zh.md) | 移动 CEL 画框，调整纸张范围，放置消失点。 |

## 编辑和绘制矢量

| 主题 | 可以查到 |
| --- | --- |
| [矢量笔迹编辑](reference/vector-strokes.zh.md) | 调整线宽，连接、平滑或擦除局部线条。 |
| [选色与改色](reference/vector-color.zh.md) | 选择整条线或只修改蒙版内的部分。 |
| [填充、改色与清除](reference/vector-paint-commands.zh.md) | 修改 CEL 上色区域的颜色或结构。 |
| [路径记录](reference/vector-paths.zh.md) | 跟踪点和曲线在编辑、保存中的引用。 |
| [区域与材质](reference/vector-paint.zh.md) | 检查孔洞、面、渐变、纹理和撤销。 |
| [矢量渲染](reference/vector-rendering.zh.md) | 对照预览与输出，排查笔迹或线端缺失。 |

## 滤镜与合成

| 主题 | 可以查到 |
| --- | --- |
| [CEL 调整图层](reference/adjustments.zh.md) | 确认生效范围，重建颜色查找表。 |
| [应用滤镜](reference/filter-application.zh.md) | 选择光栅、文档或批处理接口，处理撤销。 |
| [颜色滤镜](reference/filter-color.zh.md) | 核对对比度、色阶、色调曲线与 16 位精度。 |
| [模糊与锐化](reference/filter-kernels.zh.md) | 选择卷积核，核对边缘采样。 |
| [除尘](reference/filter-dust.zh.md) | 在选区范围内清除杂点或填补小孔。 |

## 容量与失败处理

| 主题 | 可以查到 |
| --- | --- |
| [存储与工作量上限](reference/capacity.zh.md) | 分辨坐标溢出、内存分配失败和预览缓存占满。 |
