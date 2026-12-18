# 栅格导出文档准备

本文是[英文权威合同](../raster-export-contract.md)的阅读译本。

## 接口与所有权

```cpp
DocumentData prepare_raster_export(const DocumentData& source,
    const RasterExportOptions& options = {}, std::stop_token stop = {});
```

此函数根据源文档保存的 owner 栈建立独立的 32 位导出文档，同步消费源数据，返回可执行 canonical CEL/DGA 保存的完整画稿。调用方串行访问源。源 payload、物理 backing、选区、派生缓存和 history 保持不变；结果拥有新建 raster owner，不保留原文件快照或 preview。

Headless 消费入口为：

```sh
paintman_process input.cel prepared.cel raster-export
paintman_process input.cel prepared.dga raster-export --export-whole 1
paintman_process input.cel text.cel raster-export --text-font-backend qt
paintman_process prepared.cel output.png render
```

`raster-export` 接受 CEL/DGA 输出，要求输出文件与输入不同。完整候选准备并编码后才执行原子替换；准备或编码失败保留已有输出。独立的 `render` 操作按[原生图像输出合同](../native-image-output-contract.md)消费保存的候选。此 API 对应 `FILE_EXPORT_RASTER` 的文档建立阶段；图像 codec、其他格式的画框栅格化、导出对话框和批量路径命名由各自消费者处理。

## 参数与页面几何

`RasterExportOptions` 包含尺寸模式、像素宽高、DPI、`whole`、十六个类别开关、整数 `trace_type`/`trace_value` 、可选主线改色及 `text_fonts`（`RasterExportTextFonts::None` 或 `Qt`）。字体默认 `None`；`--text-font-backend qt` 显式选择 Qt 实现。类别默认值与原版 profile0 一致。宽高或 DPI 为零时使用源文档对应初值；其他提供值必须形成有效几何。`whole` 默认为 false。Trace 默认 type1、value100；改色默认关闭，存储颜色为不透明黑。

令 `px(L,D)` 表示原版 Length 换算，包括 `legacy_rt_double_to_int` 舍入。先复制 BaseInfo，再修改下列字段。Dialog DPI、frame mode、scale、flags 和其他 Length 保持源值。

裁切导出在旧 document DPI 下取整后去除边距：

```text
L0 = Length(px(L0)-px(L6)-px(L8), 0, oldDPI)
L1 = Length(px(L1)-px(L7)-px(L9), 0, oldDPI)
L2 = Length(px(L2)-px(L6),        0, oldDPI)
L3 = Length(px(L3)-px(L7),        0, oldDPI)
L6..L9 = Length(0,0,oldDPI)
```

Raster/vector 源 owner 临时减去旧 DPI 下的左、上边距，源对象不变。Frame clone 保留存储位置和 payload，由输出 BaseInfo 提供画框几何。

|尺寸模式|输出规则|
|---|---|
|Original|保留旧 DPI 与处理后的 Length|
|Resolution|替换实际 DPI，保留 Length|
|Pixels、whole|`newDPI = oldDPI * (width / px(source.L4,oldDPI))`；保留 Length，不使用 height|
|Pixels、cropped|使用相同 newDPI；将 L1 替换为 `Length(px(cropped.L1,oldDPI) * (height / px(source.L5,oldDPI)),0,newDPI)`|

请求宽度相对于源 frame 宽度，不直接替换页面 L0。裁切后的纵向比例独立计算，保留明确的 binary64 spill 顺序。Materializer 的投影坐标和尺寸则执行有检查的向零截断。

CLI 使用 `--export-size original|pixels|resolution`、`--export-width`、`--export-height`、`--export-dpi` 和 `--export-whole 0|1`。Trace 字段为 `--export-trace-type`、`--export-trace-value`，均保留 signed32 值。`--export-change-main-line-color 0|1` 启用存储的 `--export-main-line-color64`。

## 类别、遍历与输出 owner

`--export-include category 0|1` 修改类别，重复参数按提供顺序生效。API 使用 `RasterExportCategory` 索引 `options.include`。

|CLI 类别|源 owner family|默认|
|---|---|---|
|draw|`12000200`、`22100000`|开|
|paint|`11000800`、`11001000`、`21200000`|开|
|raster|`10000100`|开|
|draft|`10000400`|关|
|modify|`14002000`、`24400000`|关|
|indicate|`18004000`|开|
|shadow|`10010000`、`10040000`|开|
|select|`10008000`|关|
|mask|`20000100`|开|
|text|`40000800`|开|
|frame|`40001000`|开|
|shape|`40002000`|开|
|ruler|`40004000`|关|
|grid|`40008000`|关|
|guide|`40010000`|关|
|vanishing|`40020000`|关|

`48040800` 同时要求 text、indicate；Adjust `40000200` 总能通过类别测试，其他 family 排除。不可见 owner 仅在 `family & 03000000` 非零时保留。不可见 child 仅豁免 `11110002`、`11110001` 和 `12100001`。选中、锁定和 runtime operability 不增加导出门控。Owner、child 均按保存顺序正向执行。

输出 `11001000` 保留 primary/color 对，`10040000` 保留 shadow primary/color 对；源 `11000800/12000200/21200000/22100000` 生成 `11000800` 对。其他准入 owner 生成 General `10000100` sink，`40001000` 则 clone。Child 带 `10000` 位且存在 primary sink 时进入 primary，否则进入普通/color sink。Adjust child 不执行像素操作，其表烘焙到其他 owner 后仍留下空 General 壳。

新建 raster owner 使用输出页面宽高/DPI、depth32、零原点、opacity100、normal mode、关闭固定色、空 owner 名及默认位置 Length `{0,-1,0}`。Plane 标签采用现有 factory 的本地化名称。可选主线改色仅影响最后建立的 primary sink：物化其逻辑块，只修改 alpha 非零像素的 RGB，保留 alpha。最后选首个生产 owner（`family & 01000000`），不存在则选最后一个 owner。空输出属于明确支持的现代结果，current index 为−1。

## 物化与 Adjust

函数在过滤类别或修改位置之前，针对完整保存的源栈准备不可变[Adjust owner 表](../adjust-render-contract.md)。因此隐藏或排除的 owner 仍消费待恢复的单 owner 作用域。此公开路径仅持有活动 Adjust binder 生成的 BYTE 表。

普通 raster child 使用 `5EC960` 策略。Owner DPI 相同、无表、未开启固定色且 opacity100 时，可以按 owner 偏移直接复制。否则 ChangeResolution2 先建立目标尺寸、depth32 的临时图。源窗口使用 `sourceOwnerDPI / targetOwnerDPI`；投影尺寸与目标原点先截断，再减源原点。Child DPI 不替代该比例。[分辨率 raster 合同](../resolution-raster-contract.md)定义原版采样捷径与 typed getter。

后处理依次执行：

1. 将固定 plane RGB 经表映射，或对各采样 RGB 查表。
2. Owner opacity 低于100时，将 alpha 乘 opacity 后整数除以100。
3. CommonCopy3 将临时图混合到 sink；source mode5 对映射后的精确白色判定。

RGB 后处理跳过 alpha0 并保留 alpha，固定色不替换覆盖值。公开调用传 AlphaCopy=false，包括 source mode4。原生显示终端的高 BYTE 查表与白键顺序属于独立策略。

Vector、Ruler、Shape child 使用现有经过认证的 affine materializer，渲染目标大小的临时图。TraceType0 使用 weighted 4× resolve，任意非零值使用 modal 4× resolve；先 resolve，再查 RGB 表。Opacity 低于100的 vector/Ruler/Shape owner 将 children 分别汇集到 primary/color aggregate，再缩放各 aggregate 的 alpha 并混合到最终 sink。这类 owner 中的 raster child 同时保留逐 raster density pass 与 aggregate density pass，与原版调用链一致。

专用 bitmap line child 使用原始一位 backing 和整数 child/owner DPI 倍数。Owner DPI 不同时先建立一位 ChangeResolution2 临时图。每个物理源 span 仅扫描完整八列、八行组，残余样本不构成部分组。64样本之和产生覆盖值 `floor(255*setBits/64)`，32个 set bit 得127，33个得131。写入可触及已拥有的临时 padding；最终混合仍限于输出逻辑样本，不将整块临时图复制进输出 padding。

非零 trace type 使用黑色覆盖临时图；alpha 至少为 `uint8_t(255-uint8_t(trace_value))` 时写 plane 固定色，未启用固定色则写不透明黑，其余样本变成透明白。Type0 在覆盖累积时使用固定色，再对 alpha1..254 将 complement RGB 转换为 `trunc(255 - ((255-channel)*255)*(1/alpha))`，显式保留 binary64 倒数、乘法和减法顺序，alpha 不变。两条路径都在其后应用可选 owner density，忽略 Adjust RGB 表。Alpha127、缓存 RGB `(137,145,154)` 的结果为 `(18,34,52)`，可区分最终截断顺序。

## Text mask 物化

`text_fonts=Qt` 时，普通 Text `40000800`、Indication `48040800` owner 的精确 `40000004` child 使用原版 `642010` 路径。类别与可见性门控先于 Text 解析和可选字体 runtime 创建，因此被排除的损坏 Text 不要求字体。实际准入的请求遵循[字体后端的主线程及 application 生命周期规则](text-font-backend-contract.zh.md)；仅有 QCore 的 host 拒绝。此处独立生成 mask，不要求或消费显示缓存，也不向源发布缓存指针。

每个 child 在**源 document DPI** 下生成独立二值字形及可选指示线 mask。共享有界字体 adapter 保留原版 ReadString 变换、字号换算和分行布局；实测宽高为零时先改为一再布局。与普通显示不同，此 terminal 不抑制空 Text 已启用的指示线。Owner 宽高及 DPI 不定义 Text 几何；child DPI 必须有限且为正，document/font 限制与字体后端一致。锚点每个分量先将局部坐标与已减 crop 偏移的 owner 原点相加，检查 signed32，再将整个和乘 `sourceDocumentDPI / childDPI` 并向零截断。Mixed DPI 与裁切时必须保留此顺序。

每个 child 新建32位临时图，尺寸为输出尺寸/DPI切换前捕获的旧裁切页面。先字形、后指示线，两次 coverage 写同一 complement-on-white backing。仅 owner 浓度提供 alpha：`legacy_rt_mul_div(255,density,100)`，1%得3，50%得127。Child 浓度、mode、固定色、owner mode、Adjust RGB 表及 Trace 参数不参与此 terminal。COLORREF 仅用低 R/G/B 字节，高字节不供 alpha。

Ink 的源 alpha 为 `sa`、目标 alpha 为 `da` 时，部分覆盖保留两次独立截断除法：

```text
weight = sa * (255-da) / 255
newAlpha = 255 - (255-sa) * (255-da) / 255
newChannel = max(0, oldChannel - (255-sourceChannel) * weight / 255)
```

无覆盖或 alpha0 不改像素，目标 alpha255 不变；不透明源遇目标 alpha0 时直接替换 RGB 和 alpha255，忽略潜在 RGB。因此透明白上依次 red50、blue50 得 RGBA `(192,65,128,191)`。合并为一张不透明显示缓存会丢失交叠算术。临时图无条件分配 `(0,0)` 块，并分配裁切 mask 矩形访问的全部块，即使 mask 全白或浓度0；准备阶段保留这些物理白块，后续 canonical 保存可再 Optimize。

调用方随后按旧裁切宽高执行 ChangeResolution2/Copy1，与输出页面独立裁剪。原版近似4×/2×捷径先于 identity 判断，微小同尺寸页面也会命中。普通 identity 路径保留完整 sparse block 与物理 padding。Copy 同时覆盖透明样本和 ink，因此后一个 Text 可擦除前一个 child；输出扩大时保留旧页面前缀以外的既有像素。这是覆盖复制。

## 错误、限制与证据

源必须为有界且已恢复的内容。被消费的 opaque owner/child、损坏物理块、无效数值几何和不支持的 vector consumer 均拒绝。实际准入的 Text 默认拒绝；显式 Qt 选择启用上述普通 Text/Indication terminal，其他 owner family 下的 Text 仍不支持。关闭或不可用的后端仅在准入 Text 确实需要字体时失败。Grid/Guide/Vanishing 及其他没有原生 materializer 的 child 保留已准入的空 sink。这些规则保留现有 renderer 边界，不静默遗漏 Text 像素。

复制前先准入源 metadata 和 map node。页面 metadata、Adjust 表、源验证、采样临时图、vector 准备、COW block 与 merge 共同累计字节数和工作量。尺寸和像素数必须能由渲染器和存储类型表示。Line 物理写入若超出临时 backing 则拒绝。取消与全部异常丢弃完整候选，源、history 和已有 CLI 输出均不部分发布。

Text 权威链为 PaintMan ASM1064321–1064370 的 `681A30 → 642010`，旧页面捕获在1063717–1063737，crop 后 owner 写入在1064124–1064156，字形/指示线由 `6418F0/641A90` 生成。`640770` 定义 raw32位 terminal；rcwCmn ChangeResolution2、Copy1 定义采样与覆盖。

静态目标为 PaintMan6.6.0.0 x86 与 rcwCmn6.5.8.0。PaintMan 在12458–12469、179939–179958、1065563–1065705、1062040–1062093连接公开40261、`46E780`、`682CC0`、`681A30` 和 `680B10`。`67D350`、`67CB20` 定义类别门控与默认值；`67D580`、`681A30` 定义几何、输出列表和 density group；`5EC960/5EC4A0/5EBFA0/5EC6A0` 定义 raster staging；`5ECD60/64BBA0/650B10` 定义 bitmap 渲染；`5ED450/5DD2D0/648FD0/64A620` 定义 vector 采样及 resolve 后映射；`680B80/680E10` 定义最后 primary 改色与 current owner。Frame 几何按 `6366A0/6354D0` 消费输出 BaseInfo。

`raster_export_contracts.cpp` 检查独立映射像素、类别/可见性、作用域、sink、页面几何、阈值相等边界、complement 算术、采样模式、padding、源身份、分配拒绝与取消。`raster_export_cli_contracts.cpp` 执行真实 CLI，保存/重开 CEL/DGA，比较保存候选生成的完整 PNG，并检查输出保留。`text_raster_export_contracts.cpp` 新增67项检查：字面mask算术、物理白块、mixed-DPI/crop顺序、空Text/空行、忽略modifier、按需准入、多child覆盖、微小页面采样捷径、页面放大/缩小、取消，以及真实CEL/DGA CLI失败保护。macOS arm64七项focused suite全通过：Text Raster Export67、字体22142、不可用分支2、Raster Export80、Raster Export CLI39、Resolution Raster182、Document History6018。复现命令见英文合同。公开C++ options布局变化要求consumer重编，CEL/DGA schema不变。

静态证据与重建测试不证明原版 runtime pixel golden、任意浮点控制状态、其他版本、UI/UX、Windows 或实体输入行为。

## GUI 偏好路由

FILE_EXPORT_RASTER现用Data/ExportRasterFileDlg的row0调用本准备API，再把临时文档传给所选图像codec。设置与目标都接受后才保存148字段profile；其他channel row和非活动字段保留原值，此owner的WhiteBack不是像素白底开关。白底属于独立图像文件框策略，见[应用偏好](application-preferences-contract.zh.md#已接入的-owner-与交互)。
