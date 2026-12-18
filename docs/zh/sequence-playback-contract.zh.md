# CEL 序列与 MotionCheck 合同

英文权威：[CEL sequence and MotionCheck contract](../sequence-playback-contract.md)。

`CelSequence`在不可变有序frame路径上管理一个live CEL Document，并显式注入load、dirty settlement和save provider。`run_cel_preview`实现20012；`MotionCheckSession`实现CEL MotionCheck的cache、clock和command后端。API不拥有widget、输入设备或Windows事件循环。Score播放使用独立的[Score MotionCheck合同](score-workflow-contract.zh.md)，预览面板共用序列模型和选中位置，以 68 × 52 的单元格显示编号和缩略图，自动滚动至活动帧。

## 导航与 Source2 Batch

同index导航在dirty settlement前返回Unchanged。不同index遇修改文档必须显式Save/Discard/Cancel：Save通过provider发布，Discard载入目标，Cancel保留当前。Open失败不替换当前index/document；nullopt表示普通Open失败，其他错误传播。结算和载入成功后才安装新文档。

Source2范围为一基inclusive；任一端点0选全序列，反向端点交换，末端钳到count。原位writer能力在导航前检查，显式skip_unwritable_inputs可过滤不支持格式。仅当首个接受目标等于原index或原范围start时执行首次forced settlement。首次clean保留live；modified Discard重载当前；首次Cancel直接退出，不restore/reload。

中间item操作实际live文档，外层history0。最终1219才Save/Wait，1跳过，2中止。Output2用sequence save provider；Output0成功发布后绑定编号目标，Output1复制后保留原binding；两者成功后清dirty。原版Output0在写前绑定且忽略writer失败，重建的延迟绑定和检查结果属于明确现代安全策略。

已开始loop后，即使取消也尝试导航原index。任何非Moved结果（含Unchanged、Cancel）都fallback重载当前，不强制换回原index。Fallback失败使completed=false并保留已保存前缀。全skip/空范围不做cleanup，属于现代空任务无副作用策略。

CurrentLease在runner借用live文档时拒绝导航、reload、save。设置、BFIL factory、loader、settlement、encoder均为同步只读provider。深data/path/generation/transient-session witness同时检查raw alias和普通修改；发现较新live修改后禁止会丢弃它的cleanup。Encoder接收私有快照；保存bookkeeping在I/O前准备，发布后只做不分配的状态安装。调用须串行，这些检查不代替线程同步。

## CEL_PREVIEW

即时导航next并在末尾wrap，保留最后到达index；无FPS、timer或lazy image cache。单frame在Unchanged停止。Headless最多一百万步，可注入exit pump。

导航启用原版LAYP继承：按stored order扫描material owner，同owner优先可见draw再可见line，首个决定性owner选择模式。首个exact gray Paint owner另提供首个exact line/color的visibility，规范为0/1。目标按顺序更新对应child visibility和current，最后匹配者生效，并有native Paint-plane override。Gray仅改所选首个exact目标的visibility。Batch导航不继承此状态。

## MotionCheck 偏好和 frame

PFF精确有序字段为：Scale(binary64)；Pause、PauseTime、ShowLightTable、SelectedArea、BGColor、BlankColor(4字节)；ShowScoreLayer(2字节)；ShowVoice、PlaySound、Darken、FPSIndex、ShowShadowLayer、ShowAll(4字节)。默认Scale100、Pause0、PauseTime1、BG白、BlankC0C0C0、ShowScore2、FPSIndex2，其余0。首匹配错宽保留constructor值，raw transport不钳制。执行要求有限Scale(0,10000]、FPSIndex0..5、PauseTime0..3600。

播放range严格inclusive且至少两frame。初始live文档（含未保存内容）在session建立时冻结；其他frame惰性载入临时data，不导航sequence，每个cache只创建一次。普通Unavailable帧只填BG；loader/render异常使session失效且不保存偏好。LightTable要求合法32bit/order3、几何/DPI及完整tile，backing冻结并计费。

固定区域为初始page或含origin的选区bounds；ShowAll按各已载入frame的全page。Scale<100按原版rounding缩cache，>=100保持未缩尺寸，显示缩放留给view。缓存和不可用帧的替代图均在分配前检查尺寸和存储大小。

Motion用native output request处理完整准入stack，排除selection及可选shadow。OnlyLine改child visibility而保留隐藏vector owner；二值Paint沿强制production visibility/opacity。Formal Line（含64bit owner）用page-sized target32 AA2 temporary及负owner XY。Paint/Select、Temp用同一request几何；Shape/Ruler沿已准入普通helper。Unsafe普通Line/Pure组合明确拒绝。普通Text/Indication由显式MotionFrameRequest::text_fonts=MotionTextFonts::Qt启用，默认None拒绝可见非空Text。私有正placement mask支持mixed child DPI和owner density0..100，先glyph后leader，无owner2/4栈停止，忽略child共同modifier及Adjust颜色。隐藏/OnlyLine排除和空Text不初始化字体；可见非空density0/离页Text仍验证字体。外部显示cache不消费，session快照递归清除其引用，见[Text字体合同](text-font-backend-contract.zh.md#cel-motioncheck-text)。

Root cache为白色补色RGB；LightTable单独再乘alpha后插入；缩放前用整数shift terminal合显式BG。每个256像素source物理tile交集映射到完整destination，分母为source交集。目标tile宽较小时用截断的12bit bin step及整数均值，各source tile重新开始，保留原版丢尾；否则Stretch使用quotient/remainder误差相位。空交集和空bin显式填BG，不重现原版unchecked行为。

Source快照、已有session cache、LT、result backing、PreviewImage、私有Text字体/mask生成和vector helper共同核算存储。工作量包含准备与渲染。这些计数不表示进程峰值内存。worker的图/material证书仍适用。

## Clock、命令和持久化

调用者提供非负单调毫秒。FPSIndex0..5为30/25/24/12/10/8，周期整数1000/FPS。每tick自动clock最多前进一帧，不catch-up，显式command按传入顺序执行，载入/render前设deadline。首循环只接受Escape27；完成后启用其他命令并立即wrap。后续循环在Pause启用时按PauseTime秒显示BlankColor。Blank阶段忽略普通命令。

| 命令 | warm-up后行为 |
| --- | --- |
| 1/3、2/4 | previous/next并wrap，暂停 |
| 5、6 | first/last，暂停 |
| 7、8 | Play/Pause；从暂停恢复时立即前进一帧 |
| 9、10 | toggle HUD/Exit |
| 11–16 | 设置FPSIndex0..5并播放 |
| 32 | 切换play/pause；恢复时立即前进一帧 |
| 27 | 包括warm-up/blank在内均退出 |

Play/FPS从当前clock重启下一deadline。递归tick/close拒绝；tick失败使session失效，后续不得产生null-frame事件。close是唯一持久化点，返回可保存到Data/MotionCheckDlg的更新PFF。CEL不将Score/voice/sound/Darken字段解释为播放功能。

## CLI、依据及验证

```sh
paintman_process recipe - batch-sequence --frame A.cel --frame B.cel \
  --current 0 --first 1 --last 2 --dirty discard
paintman_process A.cel - sequence-preview --frame A.cel --frame B.cel --steps 3
paintman_process A.cel frame.png motion-check --frame A.cel --frame B.cel \
  --steps 3 --tick-ms 41 --prefs motion.pff --text-font-backend qt
```

text-font-backend qt在application主线程显式启用现代Qt Text adapter，不增加PFF字段；未知或重复provider在PNG/偏好发布前失败。current零基、range一基；dirty默认Cancel。tick-ms提供逻辑clock，不sleep或模拟输入；blank event导出BlankColor。command整数在最后请求tick提交；偏好只在成功正常close后写出。Batch current/files及accepted数字包见[BatchSet合同](../batch-set-contract.md)。

静态锚点：PaintMan6.6.0.0 x86 Source2范围/结算1158182–1158602、cleanup1158684–1158712、46D700导航178309–178667、LAYP201995–202572及206110–206328；Motion440500的0x201/203为1082784/1084393，AA2分派105231–105253、926231–926255、794581–794594，缩cache为68C6D0。batch_driver及batch_workflow_cli专项覆盖字面像素、clock、偏好、live所有权、失败及生产命令。本轮未执行原版、UI/UX、真笔/鼠标或Windows验证。

本次Text扩展在macOS arm64通过十项focused：Text MotionCheck9049、Text View DPI8778、Text Image DPI49319、Text Density9314、字体22142、不可用分支2、Preview6425、Batch driver77、Batch workflow CLI48、Score MotionCheck68 checks。新增专项覆盖两owner、mixed DPI及浓度0/1/50/100、独立BYTE/BG算术、LightTable顺序、owner/child逆序、owner2/4不停栈、忽略Adjust、负坐标/子区、Scale50 bin、默认/无效/重复provider、QCore-only延迟初始化、取消、共享retained预算、raw-cache别名隔离和真实双帧CLI PNG像素。公开C++ request/Preview option布局变化要求consumer重编，CEL/DGA/PFF schema不变。
