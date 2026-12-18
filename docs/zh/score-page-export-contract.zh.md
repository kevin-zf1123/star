# 摄影表栅格页导出

`export_score_pages` 将有序、已登记的摄影表源渲染为普通图像文件，对应 PaintMan 普通 CutFolder 栅格 worker 的页图 producer。本文是[英文权威合同](../score-page-export-contract.md)的中文镜像。矢量时间轴及 mode2 `page.swf` 的 writer 边界见[CutFolder SWF 合同](../cut-folder-swf-export-contract.md)。

## 接口与所有权

```cpp
struct ScorePageSettings { int three_seconds, all_frames; };
struct ScorePageFont {
    std::string family{"MS UI Gothic"};
    int dpi{96}, screen_dpi{96};
};
ScorePageLayout score_page_layout(const ScoreData&, int page, ScorePageSettings);
DocumentData render_score_page(const ScoreData&, int page, ScorePageSettings,
    const ScorePageMetadata&, const ScorePageFont&, std::stop_token = {});
std::vector<ScorePageResult> export_score_pages(
    std::span<const ScorePageSource>, const std::filesystem::path& output_directory,
    ScorePageSettings, const ScorePageFont&, std::string_view format,
    BatchImageCodecs = default_batch_image_codecs(), std::stop_token = {});
```

页索引从0开始。`ScorePageSource` 借用 `ScoreData`，提供源文件名、源关联的标题/话数，以及其他受保护文件。导出器在第一次字体或 codec 回调前复制所有摄影表、元数据、保护路径和字体环境；调用方须在初始复制期间保持输入稳定。独立 renderer 在返回前借用稳定输入。两种 API 都保留源数据和历史。

两个布局字段必须显式传入，任意非0值启用分支。原版 `CScorePrint` 构造器未初始化二者，ScoreImage 也未执行普通打印的设置赋值，因此没有可恢复的确定默认值；API 表示明确接受的字段状态。

## 分页与绘制

对于图层数 L，`group = three_seconds ? 16 : 8`，`g = (L + group - 1) / group`，`r = group * g`。每列含 `72*g` 帧；三秒布局一列，另一布局两列。固定72与摄影表 FPS 无关。页数为 `(frame_count - 1) / capacity + 1`。AllFrame 把末页绘制范围扩到整页容量，不增加页数。

| 布局 | 宽度 | 高度 |
| --- | --- | --- |
| 三秒 | `52*r + 484` | `301 + 1584*g` |
| 六秒 | `104*r + 519` | `301 + 1584*g` |

页面包含标题/话数、场景/镜头、秒数/余帧、页号/总页数及方向，其下是原画、台词、动画和摄像机栏。纯 ASCII 数字话数使用随附资源 `第 %d 话`；非空话数后加一个空格再接标题，空话数不加空格。标题和话数来自源根的 `text_04`、`text_10`；无关联时为空。栏位和元数据标签使用随附 CP936 资源，包括“摄像机”。

绘图流保留元数据框、y16 分隔线、分开的数值半框及分隔图元、标题位置、实际图层竖线、绝对偶数帧号，以及普通/guide/秒/末帧横线的宽度和端点。原画曝光文字为9点粗体，动画及其他小字为9点常规，元数据值为18点常规。原画 marker 优先级为文字、空心圆、实心圆、清除叉；动画为文字、清除叉。carry 初值从第0帧扫描到当前列首帧，hold 使用前后各三帧内最近标记。台词只消费前六个 raw 字节。

方向、图层名和 motion Text 是 wire RCString，其私有绘制投影先执行原版 ReadString 字节变换，再按首 NUL 解码：CR 检查 `i+2`，按条件移动后续 C 字符串字节，并把 `i+1` 覆盖为 LF。例如 `A\rB` 投影为 `A\r\n`，原 NUL 被覆盖时后缀可能重新可见。单元格标签、台词不走此变换；已是 runtime 文本的源根元数据也不重复变换。便携文字域使用 CP936 解码。页图私有对象reader保留Text的NUL后缀，不放宽公开可编辑对象codec。所有ScoreData输入均按其wire字节合同处理，包括编辑调用方提供的值；不凭CRLF猜测runtime来源。扩张文字保留在内存中，不重新编码进16位字符串长度。

栏位 visibility 只控制批注，不控制曝光格线。每栏 body clip 内先画 motion，再画 pencil；原画 clip 排除帧号栏。Text 保留可选背景/边框、前景色和 inset 矩形；Fade/Overlap 保留未经排序的端点。箭头头部使用原版角度常量、两次整数旋转及截断的杆线中点。普通线在 LineTo 前按各非0 delta 的符号延长终点，箭头杆线使用 raw LineTo。Pencil 按每组原始相邻点延长终点，下一段从已延长的终点继续。

## 字体与栅格适配器

实际绘制需要可选 Qt 字体后端及其主线程/offscreen application 生命周期；纯布局不需要 Qt。`dpi` 提供字体 DC DPI，`screen_dpi` 提供 base96 的原版 dialog 缩放输入。signed logical height 按 `-MulDiv(points,dpi,72)`、signed16 转换和恢复的 HiDpi 转换生成；96/96 下固定字体请求高度-12/-24。

Qt 适配器使用指定字体族、粗体状态、关闭抗锯齿、顶端对齐、单行末尾省略及矩形自动换行。非0 logical height 映射为绝对 pixel size，0映射为12像素。这是显式便携映射，不复现或认证 GDI 的正 cell-height 匹配、默认字体、DRAFT quality、安装字体替换和精确字形/边缘覆盖。Flat-cap path 保留线段端点意图；CPU 三角函数保留分阶段整数转换和原常量，不保证原版 x87 末位。

输出为144 DPI、32位 General 栅格文档。Base/dialog DPI144，frame mode/flags0，中心按整数 `width/2`、`height/2`。owner 和唯一 child 使用原生资源名称、selected flags `{0,1,1,0,0}`、mode1/density100，以及 value0/unit-1/reference0 的位置。逻辑像素复制 BGR 并强制 alpha255；所有触及的256方块在页面外保留白色/alpha0。1351×1885 页面中心为675/942，共48块，末块{5,7}的逻辑区域为71×93。

## 选择、发布与失败

输出目录就是当前输出 CUT 目录。单页为 `源basename.ext`，多页从 `源basename_1.ext` 开始；源及页按输入顺序处理。格式选择要求普通 category1 且存在 encoder，然后使用 descriptor 的第一个扩展名；空、未匹配或无 writer 的选择回退 CEL。显式 SWF 请求拒绝：该 API 不生成 bitmap SWF，也不替 mode2 caller 偷换格式。

所有计划文件名和受保护输入身份在首张页图前检查。有界 ASCII 路径策略拒绝调用方 symlink、包括 hardlink 的源别名、忽略 ASCII 大小写后的输出重名及不安全路径成分。已有无关文件和目录保留。原子替换前再次核对输出身份、取消和源等价性；调用方负责操作期间文件系统稳定，检查不提供并发文件系统事务。

每页完整准备后才调用 writer。普通 encoder/I/O 错误记录到该页 `error`，保持 `saved=false` 并继续后续页，对应原版忽略 Save 返回值。成功项返回源索引、零基页号、路径和字节数。准备错误、取消、分配/资源失败及安全拒绝中止，保留此前已发布页。资源异常传播和原子文件是现代安全策略，与原版 plugin 吞分配异常、直接截断写出分开。

快照、绘图命令、位图和图块准备、字形估算、图元遍历和编码输出共同计入存储和工作量。计数器和缓冲区遵循[资源核算](resource-accounting-contract.zh.md)，各编解码器检查自己的文件格式。原生摄影表支持 4 到 6,000 帧、1 到 100 层，参考线除数必须非零。当前页面适配器支持每项至多 65,535 字节的元数据，批注尺寸和宽度至多 4,096，字号至多 8,192 像素，字体 DPI 为 1 到 600，屏幕 DPI 为 96 到 600，绘图坐标绝对值至多 1,000,000。后面这些范围仅描述当前适配器。

## CLI 与验证边界

```sh
build/macos-arm64/paintman_process CUT/CUT.sxf OUT/CUT score-export-pages \
  --three-seconds 1 --all-frames 0 --image-format png \
  --font-family 'MS UI Gothic' --font-dpi 96 --screen-dpi 96
```

两个布局开关及输出目录必填。默认格式 CEL，字体环境默认采用上述显式96/96 profile。现有 Score 关联参数可用；CLI 从源关联读取标题/话数，并保护其 metadata、model binding、CF06及索引文件。Open/Close 沿用[Score 工作流](../score-workflow-contract.md)的 housekeeping。JSON 的 `pages` 返回一基 `page`、`saved`、`bytes`、`path`、`error`；退出0仍可含保存失败项，中止则返回失败状态。

静态来源为PaintMan6.6.0.0 x86、随附 RCW 与资源。PaintMan：普通 worker `6832E0→6857D0`，扩展名1069536–1069662，ScoreImage `6824A0`1064660–1064989，bitmap转移 `681120`1062623–1062856，布局 `500350..501210`，绘制 `501480..504530`，源元数据302020–302099/420867–421030，整数中心115243–115286。RCW：字体65746–66123及13995–14318，线段67772–68203，ReadString20334–20384，offscreen clear144229–144345。`retas_win32/PaintMan/share.sys`810–820及1004/1028提供标签和名称原字节。

专项验证覆盖字面绘图命令、末页/整页、字符串、字体、批注、实际offscreen像素、CEL重开、PNG头、回调、取消、资源/路径失败、保存失败继续、关闭字体后端和真实CLI关联。它们建立静态证据下的重建core/CLI行为；原版执行、GDI/font golden、UI/UX接入、Windows、真实数位笔、鼠标控制和设备验证仍在范围外。
