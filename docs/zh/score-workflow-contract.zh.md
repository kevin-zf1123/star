# Score CutFolder 与 MotionCheck 工作流

英文权威：[Score CutFolder and MotionCheck workflows](../score-workflow-contract.md)。

ScoreWorkflow 拥有 ScoreDocument 和非持久的父目录 CutFolder 关联。create_score_cut_folder 串联 New Cut 与 SXF 创建；ScoreMotionCheckSession 输出不可变播放帧、Voice 原始文本与声音请求。它们提供 headless API 和生产 CLI；窗口、输入处理与控件仍属 UI。

~~~cpp
auto score = retas::ScoreWorkflow::open("/work/CUT/CUT.sxf", load_settings);
if (const auto* folder = score.cut_folder()) {
    retas::ScoreMotionCheckSession player(score.document(), *folder, settings);
    auto event = player.tick(0);
    auto stop_requests = player.close();
}
score.close();
~~~

## CutFolder 关联与创建

Open 先解析 SXF，再通过现有 MN6/MNG loader 准入父目录；仅 kind1/2 建立关联。准入、加载和子集合展开共享 CutFolder 预算。普通关联失败保留已打开的 Score 和诊断；取消、分配失败及资源超限向外传播。加载可能发布缺失的模型缩略图或新 CF06，遵循[根加载](../cut-folder-root-load-contract.md)与[子目录 owner](../cut-folder-children-contract.md)合同。

Save 先发布 SXF，路径变化时重建关联。同路径普通 Save 保留子目录缓存。显式 SXF Save As 即使选择相同路径也刷新；CSV/TSF Save As保留源SXF绑定，发布后刷新原关联；显式 refresh 同样释放再加载。最后 release 关闭待写 CF06；发布失败保留旧 owner 供重试。Close 显式且幂等，析构不写文件。移动转移 owner，禁止复制与移动赋值。Session 构造后不保留文档或 root 借用；构造和 owner 操作要求串行访问。

重建以 CutFolderRootManager 适配所有权，不复制原版进程级 Browse 身份、Shell alias 或窗口刷新。默认资源标签为空，可显式提供九个机器字符串。空扩展列表使用已注册可读图像 codec。模型沿用 loader 的 native-root/location 映射；未提供 native root 时，Windows 使用 Score 父目录，portable host 用虚拟 C:\ScoreCut 映射到 metadata 父目录。

New Cut 先提交根，再可选创建同根 basename 的 SXF。CreateScore 默认 true。Length 必须来自调用方接受的数据，LayerCount 来自 root layout；原版缺失偏好时的两个对话框默认值尚未确认。Score 使用24FPS、FrameDisp8、GuideLine6、Page144、接受的背景标志，以及 metadata text_1c/text_28 的 Scene/Cut。现有 New Score 保持4..6000帧、1..100层及未确认第六 setting0。

RCNumber 接受正十进制1..9999和最多三个 ASCII 字母后缀，转为大写。无效文本得到0，与原调用方忽略解析结果一致；int32 溢出拒绝。已存在 root 经重建既有 creation gate 跳过整个工作流；原版外层调用方未检查 root creator 返回值。普通 Score 阶段失败返回 score_error，保留已提交 CutFolder。SXF 原子发布不留下原版预建空文件；取消和资源错误也可能发生在根已经提交之后。

## 曝光与素材解析

范围为零基闭区间，只有(0,0)代表整表。其他相同端点可调用单帧 worker；selected 命令要求不同边界并规范化顺序。不增加 CEL 的至少两帧或非空素材门槛。整表沿用 ScoreDocument 的4..6000帧输入 profile；原版 worker 本身还可接受一帧整表。

ShowScoreLayer1 选择 FIRST/Primary，其他值选择 SECOND/Derived 数据；仅 selector1/2 有素材组。非零 field 列可见。投影后的层名与目录 basename 按 ASCII 不区分大小写匹配。Kind1 先查 BG，再查 FIRST 的 Key Animation 或 SECOND 的 Inbetween，不查 Layout。Kind2 全部属于 Inbetween，即使名字带 BG/Layout 特殊位也不构成 FIRST/common。

从 frame0 扫到当前帧：marker bit1 更新 held exposure 的首 NUL 前缀；否则 bit8 清空；其他标记保持。空曝光与未命中组不贡献像素。FIRST 对 CF06 保存的 number 精确区分大小写比较；SECOND 双方解析最右正数字串、钳至6000、最多两个位置的大写后缀，不去掉文件扩展。首个匹配 CF06 项的 filename 才决定实际路径。

SECOND 数字限恢复的 ASCII profile 和安全255字节。溢出、不安全 CF06 路径分量、直接 symlink 和特殊文件拒绝。无 decoder、坏图像或 renderer 异常使播放失效，不复制原版未检查 Open 返回值的行为。SXF/CF06 raw transport 的编码合同独立保留。

## 帧与缓存

默认尺寸取 CutFolder Frame lengths4/5，在 main DPI 换算。ShowAll 跨 bank、可见列和闭区间取源 page 最大宽高，空结果回退 root Frame。零/无效尺寸明确拒绝，不读取原版全局 animation-paper fallback。

源使用已有 Motion request：target32、scale1、AA2 Line、可选 Shadow，无选区或 LightTable。ShowAll 复制 page；否则以 Frame position 减去截断的半 Frame 尺寸求 crop，左上复制到 destination0,0，并截到 crop/目标边界，无自动居中或跨 DPI 重采样。越页读取透明，保留对应目标 padding。

列从末到首合成到透明白。Darken 跳过透明源，取 RGB 最小值和 alpha 最大值。普通模式跳过源 alpha0/不透明目标，不透明源向透明目标直接复制；其余8位通道为：

~~~text
weight = floor(sourceAlpha * (255 - destinationAlpha) / 255)
alpha = 255 - floor((255 - sourceAlpha) * (255 - destinationAlpha) / 255)
channel = max(0, destinationChannel - floor((255 - sourceChannel) * weight / 255))
~~~

缺少条目/文件时，以恢复的六顶点 polygon 和共享 inclusive scanline 绘制两条 width2 DrawSegment，packed0xFF0000FF 显示为不透明蓝色。未命中组、空曝光和无法解析的 SECOND 曝光不画叉号。

完整补色缓存经过共享 Motion 终端：显式 BG 的8位 shift、物理256像素 tile 交集、12位 reduction 和原版 Stretch phase。Scale<100 按 native rounding 缩小；>=100 保持缓存像素，放大由呈现层负责。Text/font 和矢量 consumer 限制仍是独立缺口，明确拒绝。原版 Score worker 不消费 FF07 Motion/Pencil 或 Camera lane。

Cache identity 比较可见列 resolved exposure，ASCII 不区分大小写；非相邻匹配共享首个 cache 的惰性渲染。Voice/FF07 不参与 identity，event ID 从1开始。路径、CF06、曝光、Voice、settings 和 codec 描述符均冻结，文件在实际到达时读取，包括 ShowAll 尺寸预读。

尺寸必须为正且可转换为原始坐标。输入、解码数据、元数据、预览准备、列渲染与会话缓存共同核算存储和工作量。ShowAll 累计计费已释放的预读/解码，不代表峰值 live 内存。每帧重新计算工作预算，存储由 retained seed 开始。Codec callback 自行负责内部内存并返回有效数据。递归 tick/close 拒绝；callback 不得销毁活动 session；这些 guard 不提供线程同步。

## 时钟、Voice 与声音

初始 FPS 为 Score 正 uint16 FPS，忽略 FPSIndex。周期为整数1000/FPS。每 tick 最多自动前进一次、不 catch-up，自动前进后重设 epoch。显式命令批次先形成可观察显示，后续 tick 才自动前进；FPS 和暂停恢复保留旧 epoch，因此下一 tick 可以立即到期。调用方提供单调时钟，不 sleep、不持有事件循环。

HUD 初始开启。播放中的导航1..6先暂停当前帧、不移动，后续暂停态命令才执行导航。Warm-up 仅接受 Exit10/Escape27。首次到末帧就允许 BlankColor 暂停，blank 同样只接受 Exit；到期回绕并完成 warm-up。

| Command | Warm-up 后暂停态行为 |
| --- | --- |
| 1 / 2 | 上/下一个不同 cache，回绕并暂停 |
| 3 / 4 | 上/下一个单帧，回绕并暂停 |
| 5 / 6 | 首/末帧并暂停 |
| 7 / 8 | 播放/暂停；恢复时先前进 |
| 9 / 10 | HUD 开关/退出 |
| 11..16 | 临时30/25/24/12/10/8FPS并播放 |
| 17 | 恢复 Score FPS 并播放 |
| Space32 / Escape27 | 切换播放暂停/退出 |

ShowVoice 返回当前帧之前最后非空的六字节文本，空行保持；字形排版和高亮仍由呈现层负责。

PlaySound 与 bound sound 都存在时，范围起点请求 Play(1,trunc(frame*600/ScoreFPS),trunc(last*600/ScoreFPS))，仅在 warm-up 完成后；首个预热循环跳过 Play。恢复先前进再请求；回绕首帧可保留原版重复 Play。首帧的 playing 显示迭代也可再次请求，包括迭代结束时变为暂停的导航/暂停命令。PlaySound且已绑定音频时，每次 paused 重显请求 StopIfPlaying，paused 导航不启动声音；临时 FPS 不改音频时间基。暂停发条件 Stop，由 sink 检查 IsPlaying；退出、异常和析构只发一次全局 StopIfPlaying，不受 PlaySound 或绑定状态限制。无 sink 时由 event/Close 返回动作。`make_score_motion_audio` 把这些动作接到共享PCM player；独立41042/41043与设备所有权见[声音播放合同](score-sound-playback-contract.zh.md)。QuickTime/硬件时序不属于静态等价结论。

播放不改 Score history、dirty 或偏好。41002 adapter 的 result2 取消；其他 result 保存接受的 MotionCheck 字段并保留未知偏好。1219 仅在对话框前 Whole 已 enabled 时附带播放请求。

## CLI 与依据

~~~sh
paintman_process CUT/CUT.sxf - score-context
paintman_process CUT/CUT.sxf frame.png score-motion-check \
  --prefs motion.pff --steps 5 --tick-ms 41
paintman_process CUT/CUT.sxf saved.pff score-motion-settings \
  --prefs motion.pff --accepted accepted.pff --result 1219
~~~

Context 输出为-或 SXF/CSV/TSF Save As；播放输出为-或 PNG，blank 写 BlankColor。Selected 规范化不同边界，first/last 直接传 worker 闭区间；command 在最后 tick 执行。播放不保存 PFF。Settings Cancel 保留输出，1219 先保存再真正启动 headless 播放。JSON 统计声音请求，不打开音频设备。

score-cut-create 复用 cut-root-create 的 metadata/layout 选项及九个显式标签，另有 --frames Length、--create-score 0|1 和 --add-bg 0|1。启用 Score 时必须提供 Length 和 --root-layers，不虚构原版未确认默认值。

静态依据为 PaintMan6.6.0.0 x86：public50AD50/524B50，New423F40/421DD0，关联4F6600及 New/Open/SaveAs caller，组4F76A0，曝光4F8DA0，Voice4F9010，等价4F91F0，尺寸4F9530，帧4F9720，播放68EAA0及终端68C6D0。配对rcwCmn6.5.8.0 x86 DLL提供 RCNumber10525D70、DrawSegment/FillPolygon 和越页 cursor 读取。

macOS arm64 上，paintman_score_motion_check_contracts 的68项检查、paintman_score_workflow_cli_contracts 的71项检查全部通过。16项受影响 CTest 全部通过，覆盖 Score 编解码/编辑/声音/交换格式、Preview、Batch 和 CutFolder ownership。现有 paintman_ui target 编译通过，未执行 UI。未执行原版 runtime、UI/UX、真笔、鼠标控制、Windows 或物理音频验证。

独立全列 SWF 导出器通过 `score-export-swf` 使用本关联，见[Score SWF 合同](../score-swf-export-contract.md)。它按原生帧/cache 语义导出 Primary/Derived 列，逐文件原子发布。workflow Open/Close 保留本文所述关联整理写入；const 导出 API 消费已展开 root，不改变其索引。

## Stylos 2.6 渲染

使用 `score-motion-check --stylos` 选择 Stylos 像素处理和原生大端摄影表组别偏好。每张画稿先由白底补色缓存转换为直通道，再参与摄影表合成。线稿与摄影表两个阶段对部分覆盖使用 Stylos 的八位移位运算。缺失曝光绘制红色对角线。帧时钟、声音和编辑状态由前台应用管理。只读 CutFolder 可为并发的 `render_frame` 调用提供独立于播放状态的曝光计划。

Windows 版在文档分辨率下使用 GDI 单色掩膜绘制可编辑文字和指示引线。画框、网格、辅助线和灭点辅助层不参与 Stylos 动检画面的合成。

画稿名称使用本地编码时，可用 `--metadata-code-page` 指定工程代码页，例如简体中文使用 `936`。Stylos 模式的命令行以只读方式打开镜头文件夹。
