# 在命令行检查画张和执行操作

[English](../command-line.md)

要查看 CEL 或 DGA 的图层、平面和已分配图块，用 `paintman_inspect`。要编辑画张、渲染图像、修改曝光或运行批处理，用 `paintman_process`。STAR 的窗口、设置和数位笔参数见[桌面命令行](studio.zh.md#桌面命令行)。

## 构建工具

先[递归检出源码](../../README.md#get-the-source)，准备 CMake、Ninja 和支持 C++23 的编译器。在仓库根目录运行命令。示例使用 POSIX shell，把处理结果写到新建的临时目录。

```sh
cmake -S . -B build/core -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/core --target paintman_inspect paintman_process
build/core/paintman_process --help
```

这两个目标链接 [`retas_core`](../../CMakeLists.txt)。需要系统字体的命令要在配置时开启 `-DSTAR_PLATFORM_TEXT=ON` 并提供 [spiderUI SDK](../../README.md#use-a-prebuilt-sdk)，运行命令时加 `--text-font-backend system`。支持的操作见[文字绘制](reference/text.zh.md)。

## 画一条线，导出小尺寸 PNG

```sh
p=build/core/paintman_process
inspect=build/core/paintman_inspect
src=tests/fixtures/blank_001.cel
out=$(mktemp -d)
"$inspect" "$src"
"$p" "$src" "$out/line.cel" line --start-raw 128 128 --end-raw 640 128 \
  --pen-px 5 --color64 ffff000000000000
"$p" "$out/line.cel" "$out/crop.cel" trim --trim-rect 0 0 64 64
"$p" "$out/crop.cel" "$out/line.png" render --png-filter paeth
"$inspect" "$out/crop.cel"
printf '%s\n' "$out/line.png"
```

[空白画张](../../tests/fixtures/blank_001.cel)有一个 32 位平面，已分配图块为零。直线命令的坐标单位是 **1/16 像素**。它从 (8, 8) 画到 (40, 8)，报告 181 个像素发生变化。裁切命令从左上角起按**像素**计数。第二次检查应显示 64 × 64，已分配一个图块。

要看整张图，在同一终端运行 `"$p" "$out/line.cel" "$out/page.png" render --png16`。要对比保存前后的字节，见[原样复制和规范保存](reference/file-io.zh.md)。

## 修改曝光

```sh
p=build/core/paintman_process
out=$(mktemp -d)
"$p" tests/fixtures/score_synthetic.sxf "$out/timed.sxf" score-exposure \
  --bank derived --layer 0 --frame 0 --count 2 --label 12
"$p" "$out/timed.sxf" "$out/rows.csv" score-csv
"$p" "$out/timed.sxf" "$out/longer.sxf" score-frame-insert --index 2 --count 2
```

轨道和帧的参数从零开始。第一条命令把张号 12 写到动画 A 轨的前两格。[示例律表](../../tests/fixtures/score_synthetic.sxf)的原画和动画各有六列，全长 24 帧。CSV 的第一帧标为 1。用 CP936 打开此处生成的 CSV 可读到中文表头。最后一条命令在第三帧之前插入两帧，结果为 26 帧。

Primary 和 Derived 分别存原画和动画。插入一层会成对添加两列。`score-copy` 按原画曝光推导动画张号。需要逐字节相同的副本时，直接复制文件。延续、空张和导出标签见 [SXF、CSV 和 TSF](reference/exposure-sheets.zh.md)。

## 按任务找命令

| 任务 | 参考 |
| --- | --- |
| 建卡或刷新画张索引 | [`score-cut-create` 和 `cf6-refresh`](reference/cut-folders.zh.md)、[MN6、CF6 和缩略图](reference/cut-metadata.zh.md) |
| 修改余白、分辨率或辅助线 | [尺寸、裁切和旋转](reference/canvas-geometry.zh.md)、[画框与用纸](reference/frames-and-guides.zh.md) |
| 画线、图形或渐变 | [作画命令](reference/drawing-tools.zh.md)、[笔压和仿制](reference/raster-strokes.zh.md)、[填充和渐变](reference/fill-and-gradients.zh.md) |
| 编辑矢量线和区域 | [Stylos 钢笔](stylos-vector-pen.zh.md)、[线宽和橡皮](reference/vector-strokes.zh.md)、[矢量上色](reference/vector-paint-commands.zh.md) |
| 复制内容或修改图层 | [选区](reference/selections.zh.md)、[浮动变换](reference/floating-selection.zh.md)、[图层转换](reference/layers.zh.md)、[平面间转移](reference/plane-commands.zh.md) |
| 复用已保存的设置 | [偏好设置](reference/preferences.zh.md)、[颜色替换](reference/color.zh.md)、[滤镜配方](reference/filter-application.zh.md)、[批处理](reference/batch-processing.zh.md) |
| 交付画张或连续帧 | [PNG、EPS 和 SWF](reference/image-output.zh.md)、[动检、声音和律表导出](reference/playback-and-output.zh.md) |

## 在脚本中判断执行结果

[处理工具](../../src/cli/process.cpp)按 `输入 输出 操作 [选项]` 的顺序接收参数。短横线的含义由具体命令决定。例如 `color-replace-rules` 用 `-` 作输入时从默认规则开始，`score-context` 用 `-` 作输出时只报告 JSON 结果。

- 先看退出状态，再读标准输出。[检查工具](../../src/cli/inspect.cpp)可能先打印输入信息，随后写文件失败。处理工具遇到参数错误返回 2，其他异常返回 1。
- 阅读该操作的 JSON 字段。命令成功时，图像也可能没有变化。`performed`、`changed_pixels`、`history_recorded` 和 `generated` 分别说明是否执行、修改了多少像素、是否记入撤销、是否生成结果。
- 给编辑结果单独指定输出路径。批处理可能写回原文件，先在工作副本上检查输入列表、编号和目标目录。
