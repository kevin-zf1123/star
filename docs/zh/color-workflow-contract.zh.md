# 颜色状态、原生偏好与替换合同

## 范围与所有权

`CurrentColorService` 拥有前景色、背景色和原始 UseAlpha 整数。Palette 项和 Chart 项通过值复制接收颜色，不保留指向当前色的引用。`ColorChartDocument` 拥有 Chart 历史。`ColorReplaceTransaction` 为显式指定的一组活动 CEL 文档准备替换结果，一起发布各文档的独立历史。

静态分析选择的原版是 PaintMan 6.6.0.0，x86 image base `0x400000`，配套 rcwCmn 6.5.8.0。权威来源是PaintMan、rcwCmn、色盘生命周期与 Chart/替换后端。原版替换修改驱动是 BatchItem kind22。当前/全部打开文档事务是这些 worker 的现代适配；BatchSet item 调度由独立模块负责。

颜色是无标签的数值。原生 PFF 颜色状态与 ICC profile、显示器转换、校样分别处理。Locator/共享 dialog 的呈现和应用全局偏好自动加载属于 UI/应用模块。下述显式 headless 入口读写原生颜色 owner，不替换桌面的 QSettings 集合。

## 当前色与值复制

```cpp
CurrentColorService colors;
CurrentColorEvents events = colors.set_use_alpha(1);
events = colors.pick(palette, 3, CurrentColorSlot::Foreground);
bool accepted = colors.assign(chart, {0, 3}, CurrentColorSlot::Foreground);
```

默认前景色为不透明黑，背景色为不透明白，UseAlpha 为零。非零 UseAlpha 允许 alpha，其有符号整数原样保留，不归一化为 Boolean。`color_state_word()` 打包为 `AAAABBBBGGGGRRRR`；PFF 以 A、B、G、R 顺序保存四个大端 WORD。原始 BGRA raster 存储和替换查找键使用各自的布局。

| 操作 | 状态修改 | 返回消息 |
|---|---|---|
| 64 位前景色 writer | 禁用 alpha 时强制65535，仅在不同值时赋值 | 不同值时 `3`，否则无消息 |
| 64 位背景色 writer | 禁用 alpha 时强制65535，赋值 | `3`，同值也返回 |
| `set32(slot, AABBGGRR)` | BYTE 乘257展开，使用相同 alpha 门控 | `3`，前景色同值也返回 |
| `set_use_alpha(0)` | 保存零，两个 alpha 强制65535 | 先 `3`，后 `4` |
| `set_use_alpha(nonzero)` | 保存原始整数，颜色不变 | `4` |

重复设置相同 alpha 标志也返回消息。重新启用 alpha 不恢复已丢弃的 alpha。PFF 加载直接恢复三个字段，不经过这些 setter。服务完成整个状态修改后返回事件，不调用 callback；调用者负责派发通知。

Palette/Chart 取色调用64位服务 writer。当前色写入 Palette 仅修改该色块，保留 CurrentSample 和 ColorMode。当前色写入 Chart 保留原始名称，由 mode bit4 拦截；即使颜色相同也产生一条 typed history，Undo/Redo 相应改变 modified counter。普通 `set_color()` 仍过滤同值编辑。Chart 修改所需分配都在首个活动项交换前完成；分配失败保留内容、计数与两侧历史。

## 原生 PFF owner

下列路径相对于显式提供的 preference root。Typed fragment 使用 [NativePreferenceHost](../native-preference-host-contract.md)，保留首次匹配宽度检查、C-prefix/CR 处理、有序 Close 及未被遮蔽的旧记录。四个根级 coordinator（`load_color_preferences`、`save_color_preferences`、`restore_color_chart_palette`、`save_color_chart_palette`）均有末参数为 `NativePreferenceEncoding` 的 overload。省略该参数使用 ASCII20127；显式调用把同一策略传给全部读取、leaf Close 和失败回写。底层 fragment 继承所传 host 的策略。文件存在性按调用者的文件系统判断。

| Owner | 相对 key | 字段与默认值 |
|---|---|---|
| Palette80 | `Data/ColorPalette` | CurrentSample:i32=0；ColorMode:u16=0x36；ColorCount:i32=80；Color1..Color80:u64 |
| AppColor | `Data/AppColor` | ForegroundColor:u64=不透明黑；BackgroundColor:u64=不透明白；UseAlpha:i32=0 |
| Chart A–E | `ColorChartPalette/ColorChartPaletteA` 至 `E` | ColorChartPath:RCFilePath/string；`ColorChartPaletteVisivle`:i32=0 |
| ColorReplace fragment | 调用者选定的 BatchItem leaf | AddColumns:i32=1；DelColumns:i32=1；ListSize:i32；ColorSrc-i:u64、ColorDst-i:u64、Done-i:i32，下标从零开始 |

每个 key 拥有一个 `pref.pff`。Palette 默认前七色为黑、红、绿、蓝、黄、品红、青，其余为白；canonical writer 产生83条记录、1565字节。缺失或宽度错误的标量保留当前值；只有精确宽度的 count80 才加载色块，并在首个缺失/宽度错误 ColorN 处停止。原版 ColorCount getter 失败会留下未初始化临时量，安全 reader 在这种情况下保留色块。

AppColor 各 getter 独立保留缺失/宽度错误的当前字段。Palette 文件导入只改色块，不改色盘视图状态、当前色、CEL dirty 或历史。

Chart profile reader 从空路径、visibility0 开始。文件不存在时清空引用并保留原始 visibility，恢复为独立空白 Chart。每个槽都有独立文档，即使两个槽指向同一文件。现存 CCF 使用旧格式 loader，其余扩展按 RCC 加载。RCC 打开失败清空引用，CCF 失败保留现存路径；失败 owner 尝试保存引用和 visibility，再传播打开错误。适配器在回写准备或 Close 失败时保留首个打开错误；原版只在析构中吞掉 Close 错误。普通显式偏好保存会报告 Close 错误。读取缺失引用不会立即改写 PFF。原生扩展名按最后一个点判断，包含文件名 `.ccf`，且判断 CCF/RCC 前先删除末尾反斜杠。

`save_color_chart_palette(root, slot, state)` 以 attached document 的 path 为准。文件消失会在保存前同时清空 document path 和引用，不改 visibility、内容、dirty 或历史。聚合 `save_color_preferences()` 保存提供的 Palette/AppColor/A–E 快照，并清空不存在的持久引用。写首个 leaf 前先完成五条引用的编码、长度和存在性准入；请求拒绝不会创建输出树。后续 Close/I/O 失败保留此前已完成的 leaf，没有整树原子提交。

`ColorChartReference.path` 保存原始 ACP C-prefix bytes。Coordinator 将其严格解码为 Unicode 宿主路径，现存引用保持原拼写。保存 attached document 时，将 `path.u8string()` 严格编码回 ACP。无效或不可表示的文本在修改活动 path/reference 前拒绝，与文件缺失分别处理，不触发失败回写清空。路径前缀最多32767 bytes，拒绝 control character，且必须经指定 codec 无替代地往返。这些是现代安全限额，不复现原版260字节栈缓冲。原始 host label/string API 保持独立字节合同。

相对 Chart 路径按进程工作目录解析，允许 `..`；它不是 preference subkey，也不相对于 preference root 重定位。POSIX 上解码后的反斜杠、冒号、开头 `//` 需要外部路径映射，在文件系统访问前拒绝；CP932 `ソ` 中的 trail byte5C 仍是字符一部分。适配器不推断 Windows drive/UNC 映射。Windows 分支对解码后的宿主路径调用 `PathIsRootW` 判断保存时的根路径例外，仅从写出的副本删除非根末尾反斜杠；正斜杠、`.` 和 `..` 其余保持原样。这对应原生 `RCFilePath::GetFullPath` 复制拼写而非转绝对路径的行为；保存引用不会规范化 attached document 的现存路径。设备前缀行为、原版 Shlwapi ANSI predicate 与此 Unicode adapter 在不同版本下的等价性尚未验证。

ColorReplace 没有虚构的 `Data/ColorReplace` owner。Fragment 保留调用者指定 BatchItem leaf 的 common/unknown 记录，不创建完整 kind22 BatchItem，也不调度 BatchSet。AddColumns、DelColumns 是列表偏好，不参与像素匹配。缺失 ListSize 视为零，随后补齐七条 disabled 白到白行。Done 是原始有符号整数，所有非零值均启用该行。已初始化保留行的缺失/宽度错误字段保留原值；新增到已初始化前缀之外的行必须具有完整三个字段，因为原生额外 POD 槽没有已知初始化回退。负计数拒绝，行数准入上限为65535，共享 host 的记录数/字节/扫描限制还会独立生效。

## 替换事务

```cpp
std::vector<std::shared_ptr<Document>> targets = {first, second};
ColorReplaceTransaction job(targets, rules);
job.execute(stop);  // 私有候选，可在 worker thread 执行
job.publish(stop);  // 串行化的调用线程
```

捕获与发布必须和活动文档写入串行化，且内容已经结算：没有 text preview、floating selection/transform、frame move 或 vanishing-point move。按 Document identity 去重，保留首次输入顺序。捕获冻结原始 raster backing 和源内容，同时保留独立候选文档及已有历史。

执行使用已有原生颜色 worker：包含隐藏 owner；owner depth 选择32/64位目标 cast。WORD 分支遇到首个失败 raster cast 后停止 plane 枚举，仍继续元数据处理。BYTE 专用 Nonwhite/RGB-keep-alpha、opacity mode5 白色处理、透明 sentinel、最早 enabled 行优先及不级联替换均保留 worker 合同。Paint 矢量颜色元数据在同一候选中处理。

每个修改候选获得一条 PreserveCurrent 历史。No-op 目标保留活动 dirty、redo 和 generation。发布前检查所有目标的 generation、path、owner identity 与完整源内容，包括原始 tile 字节；先准备全部最新 selection/runtime 采纳，再复查源状态与取消。活动交换均不抛异常，首个交换后不调用 callback、不再接受取消。此前取消、异常或任一目标过期均不发布任何目标。失败或已发布事务不可重用。Region selection、grid、guide 与 attached runtime 属于活动文档，在发布时采纳；随后的历史回放保留当前选区。

事务按计数类型检查目标与规则数量。`.src` 写入器另行检查其 16 位规则数。事务累计当前内容和冻结副本的字节数、最坏情况下的输出图块及逻辑像素访问量。捕获或分配失败时，所有活动目标保持不变。

## Headless 生产入口

`paintman_process input output operation` 支持：

| Operation | 输入/输出与行为 |
|---|---|
| `color-prefs-native` | 显式 root 或 `-` 默认值 → root 或 `-` JSON；色盘导入导出、标量编辑与按序值复制选项 |
| `color-replace-prefs-native` | 显式 root 或默认值 → root 或 JSON；必填 `--pref-subkey`；规则文件导入导出和原始列表字段 |
| `palette-convert` | SCS/CPF 文件；`--save-policy safe\|native\|exact` |
| `color-chart-convert` | RCC/CCF 文件；同名 policy |
| `color-chart-current` | Chart 文件 → Chart 文件；`--color64`，可选 `--use-alpha`、`--slot`、`--item page item` |
| `color-chart-extract` | CEL/DGA → Chart；空提取不创建输出 |
| `color-chart-palette-restore` | Root → 可选目标 root 或 `-` JSON；`--slot A..E` |
| `color-replace-rules` | SRC/CRF 或默认值 → SRC/CRF；可重复 `--replace-row source64 destination64 done` |
| `color-replace-generate` | 源 CEL/DGA → SRC/CRF；`--reference destination.cel` |
| `color-replace` | CEL/DGA 文件对；`--rules file` 或 `--rules-from-prefs root --pref-subkey leaf`，可重复 `--target input output` |

`color-prefs-native`、`color-chart-palette-restore`、`color-replace-prefs-native` 接受 `--pref-code-page number`；`color-replace` 仅在使用 `--rules-from-prefs` 时接受。代码页集合及默认20127与 host 合同一致。CLI 的 `--chart-ref`、`--pref-subkey` 文本为 UTF8，在使用前显式编码；其他文件路径仍为 Unicode 宿主路径。即使代码页选项在颜色动作之后出现，也先选择编码再加载 PFF；动作顺序保持不变，看起来像选项的路径值仍按值处理。纯文件转换入口拒绝此 PFF 专用选项。Chart 项目名称及其 codec 编码与路径策略独立。

Color64 参数是 `AAAABBBBGGGGRRRR` 十六进制整数，位置从零开始。颜色偏好按参数顺序编辑，先启用 alpha 再赋半透明色才会保留 alpha。Chart exact 输出使用文档原格式/内容基线，同色当前色历史本身不会使未变的序列化内容失去 exact 资格。Native CPF/CCF/CRF 转换按各 codec 能力主动丢弃不能存储的精度/alpha；Safe policy 在文件替换前拒绝不支持的损失。

```sh
paintman_process - ./prefs color-prefs-native --use-alpha 1 \
  --foreground64 800000000000ffff --assign-palette 3 foreground \
  --palette-out ./palette.scs --save-policy native
paintman_process - ./prefs color-prefs-native --pref-code-page 932 \
  --chart-ref A ./ソ.rcc 1
paintman_process ./a.cel ./a-out.cel color-replace --rules ./rules.src \
  --target ./b.cel ./b-out.cel
```

多文件替换检查输入/输出别名和父目录，随后在首个文件保存前完成全部目标的加载、计算与编码。编码输入、保留的解码源和编码输出分别累计字节数。读取器在加载下一文件前检查解码总量。现存文件 identity/canonical path 与保守 ASCII 大小写折叠拒绝重复目标，完整 Unicode 文件系统别名语义仍属平台边界。输出扩展决定 CEL/DGA 格式，JSON 分别报告格式转换和颜色修改；无修改且格式不变时原字节复制。每个文件原子保存，后续 I/O 失败保留此前完成的输出，没有跨文件回滚或原生 selective Batch history 声明。

## 验证边界

Chart 路径生命周期依据 PaintMan `487DE0`/`487ED0`/`487FF0`（ASM222689–223120）、CCF open `486B60`，以及 rcwCmn 的 `RCFilePath::GetFullPath`（60648–60737）、`GetFileName`（60320–60366）、`RCRegKey::SetValue(RCFilePath&)`（120997–121061）和普通文档打开失败路径（54278–54371）。

`paintman_color_workflow_contracts` 覆盖 CP932/936 文件路径、全部七个 leaf 的编码、缺失/损坏 RCC/CCF 引用、预检失败、相对路径和历史保持，以及独立 PFF 字节、字段回退、颜色事件顺序、Chart owner 生命周期/历史、过期 identity/backing、取消和分配失败。`paintman_color_workflow_cli_contracts` 调用生产进程覆盖显式编码、非 ASCII BatchItem 规则源、按序参数解析、profile/文件互通、精确值复制、exact-save 准入、提取、规则生成与多目标替换，以及格式、别名、解码预算失败。Palette、Chart、replacement、native-host、Document-history 专项覆盖复用行为。桌面适配器只编译；本合同验证不执行 UI、原版程序、实体数位笔输入、鼠标控制或 Windows。
