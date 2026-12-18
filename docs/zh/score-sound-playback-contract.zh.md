# Score PCM 播放

英文权威：[Score PCM playback](../score-sound-playback-contract.md)。

`ScoreSoundPlayer` 拥有准备好的 PCM 片段和一个输出 provider。宿主中的 Score 窗口与 MotionCheck session 共用 player；`global_score_sound_player()` 提供进程级设备 owner。宿主在同一事件线程串行调用，并在退出前停止输出。声音播放不改 Score 字节、history 或 dirty。

```cpp
retas::ScoreSoundPlayer player(output);
auto score = retas::ScoreDocument::open("CUT/CUT.sxf", {932});
retas::execute_score_sound_command(41042, score, player, {1, 2, 5});
auto audio = retas::make_score_motion_audio(player, score.sound_binding());
// 将 audio 传给 ScoreMotionCheckSession；player 的寿命长于该 session。
player.stop();
```

## 命令与输出所有权

`query_score_sound_command` 在 backend 可用、Score 已绑定声音且 selection mode 既非0也非16时启用41042；正在播放也可再次播放。41043检查 backend 和共享输出的 playing 状态，不要求当前 Score 有绑定。正的 global guard 禁用两者。

`execute_score_sound_command` 对未知命令或正 guard 返回 false。已识别命令即使 disabled 或空范围仍被消费。Play 先停止已有全局输出，再准备 PCM 并调用 provider；Stop 停止正在播放的全局输出。准备、取消或输出失败后保持停止。Provider callback 不得重入或销毁活动 player；guard 不提供线程同步。

41042先取 `a=min(first,last)`、`b=max(first,last)`；相等时仅把 b 换成 Score frame count。Worker 以整数 `q=600/FPS` 调用 Play mode1 的 `[a*q,b*q)`，末端不加一帧。FPS29、边界2/5得到40..100 tick；十帧 Score 的2/2得到40..200。非法范围和 FPS0拒绝；FPS大于600保留原版空范围结果。

底层 `ScoreSoundPlayRequest::mode` 的0表示整个 data chunk，1表示600Hz tick半开范围，不是播放速率。Mode0忽略 tick。输出消费时持有共享不可变片段；完成后清除 playing 并释放 buffer。新 start 先销毁旧 Qt sink，再发布替代者，因此旧 sink 的完成不能清除新 owner。

## PCM 与时间算术

`decode_score_sound_pcm` 使用绑定时缓存的 metadata 和当前文件字节，只读所选完整采样帧，不重新解析或偷偷重绑变化的文件。截断、特殊文件和直接 symlink 拒绝。容器 profile 为 WAV PCM1 或 classic AIFF、mono/stereo8/16；metadata 与文件生命周期仍见[绑定合同](../score-sound-contract.md)。

对 unsigned16.16 rate R 和帧尺寸 `F=channels*(bits/8)`，播放与波形都计算：

```text
B = floor(uint64(R) * F / 65536)
offset(t) = (t / 600) * B + floor((t % 600) * B / 600)
offset(t) -= offset(t) % F
```

播放把偏移钳到缓存 data 长度。Begin不小于end时得到空片段。PCM 长度使用带溢出检查的 64 位算术。帧数换算先除后乘并保留余数。WAV 导出时，包括奇数字节填充在内的 RIFF 长度必须能写入 32 位字段。亚 Hz 采样率可能使 B 截为0并保持 offset0；若首帧存在，波形仍返回首帧。

WAV8保持 unsigned8，WAV16保持 signed little-endian16。AIFF8每字节加128 modulo256；AIFF16交换每两个字节成为小端。AIFF8播放与波形的历史 subtract255 投影不同。

WAV整数率转为 `rate<<16`。AIFF保留原80位 rate和binary64容器 metadata。Portable 默认截断 `sample_rate*65536`；`native_fixed_rate` 可提供实测 QuickTime 位。现有静态材料止于外部 ParseAIFFHeader dispatcher，80到16.16舍入仍未知；默认值是明确的重建策略。600.5Hz mono8在tick1200先截 byte rate，选字节1200而非1201。

## 路径编码

FF06保存无 encoding tag 的原生字节。`ScoreSoundPathEncoding` 默认20127 ASCII，也可显式选择932/936/949/950/1252/65001。Windows上0选择 Windows ACP；portable host要求显式支持的页面。转换校验合法输入、可表示性和精确往返。Document在bind、copy/move、assignment、save和迁移时保留选择；以另一策略打开相同字节可保留 clean opaque reference而没有live binding。

Adapter先解码完整字符，再按冒号拆分组件。因此CP932的 `83 5C` 保持为一个字符。空/控制组件及 Unicode slash/backslash/colon拒绝。Windows/UNC绝对路径仍在portable adapter之外；原版MakeRelativePath可在不同root时回退绝对路径，因此拒绝属于重建策略，不是FF06语法。SXF不增加编码标记。

## 设备 adapter 与 CLI

有Qt Multimedia时，`make_score_sound_device_output()` 创建lazy provider。Factory不枚举设备；start要求QCoreApplication及所属事件线程。Start选择默认输出，通过[QAudioSink](https://doc.qt.io/qt-6/qaudiosink.html)发送 unsigned8 或native-endian signed16。设备不支持或为小数的rate使用portable floor-index/zero-order-hold重采样，先48000Hz，必要时44100Hz。通道/样本组合不支持或backend错误会失败。`play_score_sound_device` 拥有CLI application/event loop并等待完成或取消。没有Qt Multimedia时device start报告不可用；PCM和WAV接口仍可用。

```sh
paintman_process CUT/CUT.sxf selected.wav score-sound-play \
  --sound-first 2 --sound-last 5 --sound-code-page 932
paintman_process CUT/CUT.sxf - score-sound-play --sound-device 1
paintman_process - - score-sound-stop
```

CLI默认解码并发布WAV，不打开设备。小数rate的WAV使用48000Hz，或由 `--sound-output-rate` 显式选择整数率。`--sound-fixed-rate` 提供原生unsigned16.16位。重复 `--sound-command 41042|41043` 操作同一进程player。各次CLI调用各自拥有进程状态，Stop不控制其他进程。设备播放须显式 `--sound-device 1` 且输出为 `-`。输出不能覆盖输入Score或已绑定音频。Bind/info/clear及Score工作流接受 `--sound-code-page`；info还接受波形用 `--sound-fixed-rate`。

原版41044信息窗口显示文件名、更新日、时长和格式。已恢复控件没有声音编辑器，其控制流也不停止全局播放。现有info CLI保持只读；内部声音编辑不属于已观察的原版能力。

## 静态权威与验证范围

原版为PaintMan6.6.0.0 x86及配对rcwCmn6.5.8.0 x86。Public query/execute为50AD50/524B50；独立范围计算为507BE0，在既有PaintMan ASM的436869–437277、478083–478098及431623–431706。rcwCmn导出的Play1053FA90在126588–126848，Stop1053F0F0在125426–125444，完成1053EFE0在125272–125302，波形1053F750在126257–126308。DBCS路径转换1051B390/1051B440在58880–59020。Info517600及dialog132独立于通用Browse ShellExecute。

`paintman_score_sound_playback_contracts` 检查字面量PCM、原生偏移、小数byte rate、路径编码、全局命令和MotionCheck集成。`paintman_score_sound_process_cli_contracts` 执行实际bind/info/play/stop与WAV输出。验证范围是CPU/CLI及设备adapter编译；未覆盖原版runtime、Qt设备执行、物理音频、UI/UX、Windows、真笔或鼠标控制。QuickTime rate舍入、硬件重采样及物理完成时机不属于静态等价结论。
