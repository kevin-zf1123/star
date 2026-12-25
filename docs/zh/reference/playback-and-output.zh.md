# 预览动画并输出律表页图或 SWF 影片

[English](../../reference/playback-and-output.md) · [文档索引](../README.zh.md)

在 [STAR 动检](../../../src/studio/app/motion.cpp)中检查当前工程。帧号从 1 开始，可指定范围，也可跟随活动时间轴的可见范围，再选择播放轨道。[STAR 完稿导出](../../../src/studio/app/finish_export.cpp)使用实际律表和合成结构，包括 Core 律表所用的动画轨道顺序。需要在 STAR 外复现特定兼容操作时，可使用下列命令。

| 目的 | 入口 | 时间依据 |
| --- | --- | --- |
| 逐张浏览 | `sequence-preview` | 每步切换一次 |
| 预览 CEL 列表 | `motion-check` | 文件顺序和帧率预设 |
| 按延长格播放 | `score-motion-check` | SXF 帧和帧率 |
| 输出律表页图 | `score-export-pages` | 固定分页规则 |
| 导出矢量列 | `score-export-swf` | 每个 SXF 帧对应一个影片帧 |
| 导出矢量目录 | `cut-export-swf`、`cut-export-swf-package` | 符合条件的 CF06 记录，12 FPS |

## 预览律表或序列

第一条命令使用[镜头示例](cut-folders.zh.md)，另外两条需要已有的 CEL 文件。传入 `--frame` 后，只有这些选项列出的路径会组成序列。第一张也要显式列出。第一次计时从零开始，之后每步将逻辑时钟推进 `--tick-ms` 毫秒。多个 `--command` 在最后一次计时时按顺序执行。PNG 记录最终显示的画面，停顿期间使用空白色。

```sh
paintman_process CUT/CUT.sxf frame.png score-motion-check \
  --stylos --metadata-code-page 936 --steps 3 --tick-ms 41
paintman_process A.cel - sequence-preview --frame A.cel --frame B.cel --steps 3
paintman_process A.cel cel.png motion-check --frame A.cel --frame B.cel \
  --steps 3 --tick-ms 41
```

[ScoreMotionCheckSession](../../../include/retas/score_motion_check.hpp) 需要关联镜头，使用零基闭区间。仅 `(0,0)` 表示整表。`--selected a b` 对两个不同端点排序，`--first` 和 `--last` 还能选择同一个非零帧。`--stylos` 以只读方式打开镜头，采用 Stylos 像素运算，按大端读取双字节偏好 `ShowScoreLayer`。普通 PaintMan 播放按小端读取该值，并可能刷新[画稿索引](cut-folders.zh.md)。

[律表渲染器](../../../src/workflow/score_motion_check.cpp)在构造时保存列标签、CF06 记录、路径、台词、设置和编解码器描述，按需读取文件。独立的 `render_frame` 任务可以共享冻结后的绘制计划。`tick` 和 `close` 要串行调用，并与这些任务错开。

1. `ShowScoreLayer=1` 选原画，2 选动画。跳过 `field` 为零的列。目录名匹配忽略 ASCII 大小写。类型 1 先查 BG，再查 Key Animation 或 Inbetween。类型 2 只提供动画目录，包括 `-BG` 和 `-LO`。
2. 从第 0 帧起按 [SXF 延长规则](exposure-sheets.zh.md)扫描。原画精确比较 CF06 登记编号。动画比较最后一段正十进制数字，最大 6000，后接至多两个大写后缀位置。点号仍属于标签，因此 `1.2` 匹配 2。以第一条匹配记录中的文件名为准。
3. 空标签、无法解析的动画编号和未匹配的组不贡献画面。已匹配的组中缺少记录或文件时画交叉对角线，PaintMan 为蓝色，Stylos 为红色。解码错误会中止播放。
4. 使用主 DPI 下的画框长度 4 和 5。各源图从画框中心减去整数半宽、半高处裁切，与目标左上角对齐。`ShowAll` 预读源纸张，取最大宽高，无结果时使用镜头画框。它复制整页，不做跨 DPI 重采样。
5. 在透明白底上从末列向首列合成可见列。变暗模式对非透明源取 RGB 最小值和 alpha 最大值。Stylos 将白底补色还原为直通颜色，并使用八位移位。PaintMan 跳过透明源和不透明目标，遇不透明源与透明目标时直接复制。其余情况对字节通道使用下列整数运算。

```text
weight = floor(sourceAlpha * (255 - destinationAlpha) / 255)
alpha = 255 - floor((255 - sourceAlpha) * (255 - destinationAlpha) / 255)
channel = max(0, destinationChannel - floor((255 - sourceChannel) * weight / 255))
```

可见列的延长标签相同且仅有 ASCII 大小写差异时，即使帧不相邻也共用缓存。缓存编号从 1 开始。台词和 FF07 不影响缓存键。`ShowVoice` 沿用最近的非空六字节台词前缀。摄像机和铅笔批注由页图输出处理。

### CEL 导航与绘制

[CelSequence](../../../src/workflow/cel_sequence.cpp) 在有序路径上管理一个当前文档。跳转到当前下标返回未变化。换帧前对未保存的修改选择保存、丢弃或取消。只有成功载入才替换当前文档。`sequence-preview` 立即前进，到末尾后回绕，停留在最后到达的位置。它继承首个可判定的可见作画或线稿模式及首个匹配的灰度 Paint 可见性。只有一帧时遇未变化即停止。

`batch-sequence` 的 `--current` 从零开始，范围端点从 1 开始且两端均包含。任一端为零表示全部，反向端点先交换，末端限制到实际数量。执行器在导航前检查写入支持，独占借用当前文档。最终状态 1219 允许保存和等待，1 跳过两项，2 中止。输出模式 2 使用序列写入器，0 在成功后绑定编号目标，1 保留原绑定。开始工作后，清理时先尝试回到原下标，未移动时重载当前文件。若发现新的编辑，会跳过可能丢失这些编辑的清理。

[MotionCheckSession](../../../src/workflow/motion_check.cpp) 使用从 1 开始的闭区间，至少两帧。它冻结当前文档、未保存的编辑和传入的 32 位透写台图像，按需读取其余图像，保持序列当前位置。图像不可用时显示背景。加载或渲染异常会使会话失效。序列的寿命须覆盖会话。

初始纸张或选区边界确定裁切范围，启用 `ShowAll` 则使用每张图的完整纸张。渲染器排除选区层，可选加入阴影，将线稿绘制到 32 位 AA2 目标。可见非空的文字和指示层需指定 `--text-font-backend system`。缩放前先合成透写台和背景。低于 100% 时，在每个 256 像素物理图块内重新按 12 位步长划分采样区间并取整通道均值，空区间使用背景。达到或超过 100% 时缓存保持原分辨率。

### 时钟与命令

调用方提供单调递增的毫秒数。周期取整数 `1000 / FPS`，每次计时最多自动前进一帧。CEL 的 `FPSIndex` 为 0–5，分别对应 30、25、24、12、10、8 FPS。律表从存储的帧率开始。CEL 在播放或变速时重设截止时间，律表保留上一次计时起点，先显示一批命令的结果，后续计时再自动前进。

| 命令 | 首轮结束后的动作 |
| --- | --- |
| 1 / 2 | 律表切到上一个或下一个不同缓存，CEL 切到上一帧或下一帧 |
| 3 / 4、5 / 6 | 上一帧或下一帧，首帧或末帧 |
| 7 / 8、32 | 播放或暂停，切换播放状态。恢复时先前进 |
| 9、10、27 | 切换信息显示、退出、Esc |
| 11–16、17 | 以预设帧率播放，恢复律表帧率 |

律表播放时，命令 1–6 先原地暂停。首轮和空白停顿期间只接受退出，此时 CEL 仅接受 Esc。CEL 先回绕一次才会按设置停顿，律表首次到达末帧即可停顿。`Scale` 必须是 `(0,10000]` 内的有限值，`PauseTime` 为 0–3600 秒。CEL 的 `close` 返回更新后的 PFF 记录。`motion-check --prefs file.pff` 会把记录写回指定文件，即使输出为 `-` 也一样。要保留原设置，请传入副本。律表播放不修改偏好。`score-motion-settings` 遇结果 2 取消，其他结果保存，结果 1219 且已关联镜头时请求整表播放。

## 绑定声音并导出片段

准备一份名为 `voice.wav` 的 PCM 文件。此例直接引用该文件，在 0.1 秒处读取波形，写出 WAV，再解除绑定并保留源文件。

```sh
paintman_process CUT/CUT.sxf timed.sxf score-sound-bind --sound voice.wav --sound-mode reference
paintman_process timed.sxf - score-sound-info --sound-tick600 60
paintman_process timed.sxf selected.wav score-sound-play --sound-first 2 --sound-last 5
paintman_process timed.sxf silent.sxf score-sound-clear --sound-delete-file 0
```

[声音绑定](../../../src/workflow/score.cpp)要求已有 SXF 路径。默认复制模式把音频暂存并写入输入律表所在目录，源文件已在该目录时就地引用。与无关文件重名时失败。绑定会显示声音栏。变更绑定会标记律表已修改，不增加撤销历史。解除绑定保留声音栏的可见状态。撤销和重做保留当前声音绑定。

**`--sound-delete-file 1` 可以删除引用的音频，包括重开后绑定的文件。** 默认清除只会删除本进程拥有且文件身份已核实的副本。重开后不保留所有权。删除失败时保留绑定。Windows 使用卷序列号和 128 位文件 ID，在删除句柄上检查身份，新副本的发布需要硬链接支持。后续 SXF 保存失败无法撤销已经完成的音频删除。

[FF06 引用](../../../src/io/score/score_sound_path.cpp)相对律表实际目录，以冒号分隔路径分量，`..` 表示上一级。`--sound-code-page` 可选默认的 20127、932、936、949、950、1252 或 65001。Windows 还接受 0 表示系统代码页。先解码完整字符，再拆分路径，因此保留 CP932 的 `83 5c`。未解析的引用保留原始字节。保存到其他目录时重新计算已解析路径，声音文件留在原处。存在未解析引用时无法迁移。

[音频读取器](../../../src/io/score/score_sound.cpp)接受单声道或双声道、8 位或 16 位。WAV 要求 RIFF/WAVE PCM 1、1–65535 Hz、对齐和字节率一致且采样帧完整。传统 AIFF 要求 18 字节 COMM、块大小为零的 SSND 和 `(0,65536)` 范围内的有限采样率。读取器处理未知块及奇数字节填充，拒绝重复的数据块、格式块及截断数据，保留 AIFF 的 80 位采样率。播放使用缓存的元数据和文件当前字节。

[独立声音播放](../../../src/workflow/score_sound_playback.cpp)先将端点排序，相等时把终点改为总帧数。取 `q = floor(600 / FPS)`，播放区间为 `[first*q, last*q)` 个时钟单位。29 FPS 下，边界 2 和 5 得到 40 至 100，不含 100。律表动检则将每个帧下标乘以 `600.0 / 律表帧率` 再截断，临时变速也使用原帧率。首轮结束和恢复播放时请求声音，暂停、退出或错误时请求按播放状态停止。无界面动检命令只报告这些请求，不打开设备。

设无符号 16.16 采样率 `R = floor(rate * 65536)`，每采样帧字节数为 `F`。[字节偏移](../../../src/io/score/score_sound_math.hpp)按整数计算。`--sound-fixed-rate` 可覆盖 R。播放限制在数据范围内，超出范围的波形查询返回空值。

```text
B = floor(R * F / 65536)
offset = floor(t / 600) * B + floor((t % 600) * B / 600)
offset = offset - offset % F
```

WAV 使用无符号 8 位或有符号小端 16 位 PCM。AIFF 播放时对 8 位字节加 128 后模 256，对 16 位交换字节序。AIFF 8 位波形使用 `128 + (b > 127 ? b - 255 : b)`。有符号 16 位样本除以 256 向零截断再加 128。单声道右声道返回 128。小数采样率写 WAV 时默认以采样保持法转换到 48000 Hz，也可用 `--sound-output-rate` 指定其他整数。

进程共享的 `ScoreSoundPlayer` 保留不可变片段，换片前停止旧音频流。命令 41042 和 41043 在本进程内播放和停止。启用 `RETAS_BUILD_STUDIO=ON` 时，`score-sound-play` 指定输出 `-` 及 `--sound-device 1` 可打开 [SDL3 适配器](../../../src/io/score/score_sound_device.cpp)。开始、状态查询和停止均在创建线程执行。命令行等待播放完成或取消。另一次调用拥有独立播放器。

## 绘制律表页图

```sh
paintman_process CUT/CUT.sxf pages score-export-pages \
  --three-seconds 1 --all-frames 0 --image-format png
```

[分页](../../../include/retas/score_page_export.hpp)要求显式给出两个开关。对 `L` 层取 `g = ceil(L / group)` 和 `r = group * g`。每栏固定容纳 `72*g` 帧，与帧率无关。页数向上取整。`all_frames` 将末页绘制范围延至整页容量。八层双栏布局下，145 帧律表会生成两张 1351 × 1885 页图。

| `three_seconds` | group | 栏数 | 宽度 | 高度 |
| --- | --- | --- | --- | --- |
| 1 | 16 | 1 | `52*r + 484` | `301 + 1584*g` |
| 0 | 8 | 2 | `104*r + 519` | `301 + 1584*g` |

[页图绘制](../../../src/workflow/score_page_draw.cpp)在原画、动画、台词和摄像机栏上方显示源镜头的标题、话数、场次、镜头号、时间、页码和指示。隐藏批注仍保留网格。先绘制动作对象再画铅笔标记。原画标签用 9 磅粗体，其余小字用 9 磅常规，元数据用 18 磅常规。延长线参考前后三帧内的邻近标记。台词读取六字节。

[光栅化](../../../src/workflow/score_page_raster.cpp)使用可选的 spiderUI 字体后端（`STAR_PLATFORM_TEXT=ON`），仅计算布局时可单独运行。默认字体 MS UI Gothic，字体和屏幕 DPI 均为 96。输出为 144 DPI 的 32 位页图，逻辑像素不透明，图块填充区为透明白。[页图导出](../../../src/workflow/score_page_export.cpp)选用普通图像写入器的首个扩展名，找不到合适写入器时回退 CEL，明确拒绝 SWF。页图沿用 SXF 的主文件名。例如 `CUT.sxf` 的单页使用 `CUT.ext`，多页从 `CUT_1.ext` 开始。目标位置已有的普通文件可能被覆盖。即使退出码为 0，也应逐页检查 JSON 中的 `saved` 和 `error`。普通编码或写入失败后可继续后续页，准备、安全、资源错误或取消会中止任务。

## 导出矢量影片与工程包

[SWF 导出器](../../../src/workflow/score_swf_export.cpp)使用[单图矢量序列化器](image-output.zh.md)。首个符合要求的可见 Line 或 Paint 根确定舞台。按源 DPI 换算长度后，画框原点为 `(px(2) - trunc(px(4)/2), px(3) - trunc(px(5)/2))`。后续画稿沿用舞台，各自提供原点、DPI 和缩放。请检查 JSON 的 `generated`。有效矢量根即使几何为空也能初始化空白影片，只有光栅画稿的镜头则可能正常完成但没有影片。

```sh
paintman_process CUT/CUT.sxf out score-export-swf --swf-key 1 --swf-inbetween 1
```

[时间轴导出](../../../include/retas/score_swf_export.hpp)要求两个开关和 1–255 FPS。类型 1 按存储顺序先原画再动画，类型 2 强制动画。禁用或未匹配的列没有输出路径。组标志含位 8 时采用数字查找，其他组要求精确编号。每帧都写 ShowFrame。只有标记恰为 1 时选择画稿，恰为 8 时清除放置对象。缓存键取 NUL 前区分大小写的标签字节。两列映射到相同目录时依次写入同一路径。

画稿缺失或根不符合要求时清除放置对象，缓存 `(firstID,depthCount)=(0,0)`。空几何缓存 `(0,1)`。复用时清除旧对象，在深度 1 至 `depthCount-1` 重新放置 `firstID + depth - 1`。有边界但没有边的子对象可能占用编号，令连续回放的序列中出现空号。

[直接导出](../../../include/retas/cut_folder_swf_export.hpp)按 CF06 登记顺序遍历，每条重新加载，重复文件名也保留。文件缺失或根不符合要求时跳过该帧。每个符合要求的根替换已有放置对象并输出一帧，白底、12 FPS。`cut-export-swf` 仅为生成的影片创建目录。类型 1 按下表顺序处理选中通道，掩码 0 表示不选。类型 2 强制通道 8。时间轴路线沿用通道 4 和 8 的路径。

| 通道 | 来源 | 组 G 的路径 |
| --- | --- | --- |
| 1 | Layout | `OUT/CUT/-LO/G.swf` |
| 2 | BG | `OUT/CUT/-BG/G.swf` |
| 4 | Key Animation | `OUT/CUT/-Key/G/G.swf` |
| 8 | Inbetween | `OUT/CUT/G/G.swf` |

新建工程包时 `package/CUT` 必须不存在。只需要影片时将操作改为 `cut-export-swf`，省略 `--output-model-root` 和三个工程包开关。

```sh
paintman_process CUT/CUT.mn6 package cut-export-swf-package \
  --swf-channels 15 --model-root 'C:\Source\CUT' --output-model-root 'C:\Output\CUT' \
  --export-whole 0 --core-retas-score 1 --no-create-no-image-folder 1 \
  --mn6-label-hex 4c4f --mn6-label-hex 4b4559 --mn6-label-hex 494e42 \
  --mn6-label-hex 53504543 --mn6-label-hex 5041494e54 --mn6-label-hex 4658 \
  --mn6-label-hex 4247 --mn6-label-hex 434845434b --mn6-label-hex 43414d
```

工程包逐字节复制根目录下直接可见的 SXF。过滤或输出 TSF 时才解码。损坏的律表即使有 `load_error` 也仍会复制。两个可选过滤开关默认关闭。没有可读律表时两者都跳过。过滤只适用于原画和动画通道，按 ASCII 忽略大小写比较。

- `--enable-score-layer 1` 要求至少一份律表中首个同名列已启用。整组被过滤时报告 `filtered=true`，不创建目录。
- `--registed-score 1` 要求非空 CF06 编号能匹配任一同名列中的原始标签，不考虑标记、延长或启用状态。`001` 和 `1` 不同。两项条件可以分别由不同律表满足。指定 `--no-create-no-image-folder 1` 时，即使所有记录都被过滤，仍按原 CF06 记录数决定是否创建目录。

工程包克隆出类型 2 的根，`field_54=1`，选择值为 0。`--export-whole 0` 将长度 6–9 置零并设为单位 1，保留参考 DPI。复制 SXF 前根据计划输出的文件和目录重绑模型路径，模型图片仍在外部。至少为一份可读律表生成[配套 TSF](exposure-sheets.zh.md)时，符合条件的输出目录会得到空 CF06 索引，因为影片不属于可读图片类型。

库借用已展开的根，在编解码器回调前保存路径和索引快照。调用期间需保持对象和文件系统稳定。输出检查会保护源文件及其硬链接。按律表或目录导出的 SWF 都可能覆盖已有普通文件。跳过某部影片时该位置原有的文件会保留，需逐个检查 `generated`。工程包先准备全部数据，再依次发布影片、MN6、MNG、SXF 副本、索引和 TSF。每个文件单独原子替换，I/O 失败时已完成的文件仍然保留。命令行打开和关闭时也可能写入源缩略图或索引。

参见[序列测试](../../../tests/batch_driver_contracts.cpp)、[律表动检](../../../tests/score_motion_check_contracts.cpp)、[音频绑定](../../../tests/score_sound_contracts.cpp)、[PCM 播放](../../../tests/score_sound_playback_contracts.cpp)、[页图](../../../tests/score_page_export_contracts.cpp)、[时间轴 SWF](../../../tests/score_swf_export_contracts.cpp)和[直接 SWF](../../../tests/cut_folder_swf_export_contracts.cpp)。
