# Paper Setting

Paper Setting 依次执行画布尺寸、分辨率百分比和 Frame 位置，再发布一个文档候选。接受命令后清除选择指示与历史，包括坐标不变的单独位置接受。[英文原文](../paper-setting-contract.md)为权威合同。

## API 与命令

`retas/paper_setting.hpp` 声明 packet、备份策略、结果和查询。`Document` 提供两个重载：

```cpp
struct PaperSettingRequest {
    double ratio_x{1}, ratio_y{1};
    int canvas_anchor{9};
    double scale_percent{100};
    int frame_position{1};
    bool backup{};
};

bool can_change_paper_setting(const DocumentData&) noexcept;
PaperSettingRequest paper_setting_defaults(const DocumentData&);

class Document {
public:
    PaperSettingOutcome change_paper_setting(
        const PaperSettingRequest&, bool confirmed = true,
        std::stop_token stop = {});
    PaperSettingOutcome change_paper_setting(
        const PaperSettingRequest&, const PaperSettingBackup&,
        bool confirmed = true, std::stop_token stop = {});
};
```

Query 仅要求存在 exact Frame root `0x40001000`，不受可见性、锁定、选择或 child 有无影响。强制执行但没有 Frame 时返回 `accepted=false`。`confirmed=false` 在准备候选或写备份前返回。独占 Text Preview、Transform、Frame Move 或 Vanishing Move 会话拒绝执行。

`paper_setting_defaults` 按当前 document DPI 读取所有 Length，计算 `ratio_x=(pageWidth-leftSide-rightSide)/currentFrameWidth`，Y 同理；percent 使用当前 `BaseInfo::scale`，anchor=9、placement=1、backup=false。推导比例要求当前框尺寸为正，默认值不钳制。接受域为有限 ratio 1–10、anchor 1–9、有限 percent 10–100、Frame placement 1–5；已有文档 DPI 与 percent 必须有限且为正。

`PaperSettingOutcome::canvas_target` 记录第一阶段按锚点定位、尚未进行 resolution scaling 的矩形。`frame_position_applied` 表示实际调用位置 setter；缺 Origin 时它可以为 false，而 `accepted` 为 true。空 `backup_path` 表示没有发布备份文件。

原生命令为 `CEL_PAPERSETTING`，public 40097/local 1014。CLI 同时接受 `paper-setting`：

```sh
paintman_process input.cel output.dga paper-setting --paper-ratio 2 3 --paper-anchor 9 --paper-scale 50 --paper-frame-position 5 --paper-backup 1
paintman_process input.cel output.cel CEL_PAPERSETTING --geometry-confirm 0
```

选项为 `--paper-ratio x y`、`--paper-anchor 1..9`、`--paper-scale 10..100`、`--paper-frame-position 1..5`、`--paper-backup 0|1` 和 `--geometry-confirm 0|1`。未指定值使用推导默认值；显式 ratio 绕过比例推导，允许调用方独立提供有效 packet。CLI 输入输出为 CEL/DGA，备份使用输入路径。完整编码输出后才原子替换。JSON 报告 `accepted`、`canvas_changed`、`resolution_applied`、`frame_position_applied`、`floating_settled`、`history_added=0`、`modified_before_save`、最终 width/height/DPI/scale 和 `backup_path`。

## 三个阶段

候选先结算普通浮动内容，清除活动 typed vector indication marks 和全局 latch；Grid/Guide 状态及无关运行时偏好保持不变。

### 画布

当前框 Lengths 4/5 与纸张留白 Lengths 6–9 分别按旧 DPI 转为整数像素。X 方向为：

```text
W1 = rtDouble2Int(currentFramePixelWidth * ratio_x) + leftPixels + rightPixels
```

Y 同理。`rtDouble2Int` 使用已恢复的共享 helper：小数绝对值量化到千分位，精确 half 向零，并保留其有符号近整数分支；它不是 `std::round`。Ratio 乘的是已转换的整数 Frame 尺寸，随后才加 sides。

只有目标宽高不同时才执行画布阶段。九种锚点为 TL、TC、TR、MR、BR、BC、BL、ML、center；中间偏移使用有符号向零除法。全部准入 root 参与，包括隐藏和禁用 root。每个 root 接收 `target - rootXY`，vector pool、material、Border 和 child crop 共用该局部矩形。Paper 不执行 Fit Camera Frame 的预平移。Frame crop 保留 SetPoint(0) 对 origin 的影响，再恢复 cached root XY；Text 保留 cached XY。纯元数据 Frame/Text/Adjust child 保留 specific bytes，并允许 DPI 截断后的零尺寸；raster 存储尺寸必须为正。

该阶段将 page Lengths 0/1 写成旧 DPI 下的像素单位。Frame mode 0 另写 current-frame Lengths 4/5，并将 origin Lengths 2/3 居中；round-trip Lengths 14/15 与 `dialog_dpi` 不变。宽高相同则跳过这些 metadata 写入，即使 anchor 不同。

### 分辨率百分比

请求 percent 与当前值不同时，使用画布阶段后的实际页面尺寸：

```text
factor = oldPercent / newPercent
W2 = rtDouble2Int(actualPagePixelWidth * factor)
H2 = rtDouble2Int(actualPagePixelHeight * factor)
D2 = (actualDPI / newPercent) * oldPercent
```

Binary64 存储保留该运算顺序。只有 W2、H2 或 D2 与实际几何不同时才调用已有 resampling kernel。不同 percent 可能得到相同几何，此时跳过全部 root worker，但仍执行 metadata 尾部。`resolution_applied=true` 表示运行了 percentage 阶段，不等于像素改变。

尾部将 page Lengths 0/1 写成 `{W2/H2, pixel, D2}` 并更新 document DPI；仅 mode 0 更新 current-frame 尺寸和中心；随后把相同像素 Length 写到 14/15，把 D2 写到 `dialog_dpi`。成功后才存储新 percent。其他 margins、insets 和 frame mode 保持原值与单位；后续位置阶段按新 DPI 重新读取。

### Frame 位置

Frame mode 0 始终设置整数页面中心。其他 mode 只找首个 Frame root 及其中首个 exact Origin child `0x40001008`。缺 Origin 时不继续找后续 Frame，也不写位置，但已接受的非零 placement 仍算成功。

Placement 1–5 将 raw current-frame rectangle 分别对齐 inner paper 的 TL、TR、BR、BL 和 center。矩形来自分辨率阶段后的 BaseInfo origin 和当前框尺寸。Owner XY、child scale、angle 和 cached point 均不参与计算。CenterPoint 先加有符号矩形两边再除以二，包括负数奇数矩形；最终写入移动后 frame 的中心。Origin 使用当前 DPI 下的像素单位，child 参数不变。

## 发布与限制

全部阶段在一个私有候选中完成。接受后安装最终尺寸/DPI 下的空 selection carrier，清除浮动内容及两个历史方向，文档修改计数只增加一次，附属 temporary carrier 和 paint-history binding 失效。已有动态 Adjust renderer 在消费时重建每个 owner 的 RGB 映射；Paper 保留滤镜 payload 和运行时表，不把滤镜重新绑定到已清空的 selection。

发布前核对 source document/selection backing、generation、path、indication latch/偏好、Grid/Guide 状态，以及附属 carrier 的 identity/generation。最终 guard 还重查 modal ownership，包括自定义编码回调中新获取的 ownership。失败或取消不发布 live candidate。这是重建的外层事务策略；原版仅在单阶段回滚，可能留下已完成的前一阶段或 floating prelude。

Paper 使用已有 raster 和 typed vector geometry family，以及 Frame、Text 和纯元数据 Adjust `0x40000200` / `0x40000010`。它不施加 Image Size 的 64–20000 dialog 限制；输出尺寸必须为正，且符合原始坐标和像素计数的表示范围。有符号运算、raster layout 和 typed graph 保留已有准入限制。几何阶段共用累计 storage/work；backup marker staging 与编码字节也计入其中，编码器自身的准入和临时存储限制仍适用。

## 备份

`PaperSettingRequest::backup` 在至少一个 canvas/resolution geometry worker 运行时请求一份恢复文件。仅 placement 或仅 metadata 的 percentage 变化不尝试备份。候选冻结 floating 结算和 indication 清理后的 live pregeometry document，因而包含尚未保存的 artwork；不会复制旧磁盘文件。

`PaperSettingBackup` 提供可选的显式 `unnamed_destination`、包含图像选项/resources 的 `BatchImageContext`、可选共享 `BatchImageCodecs`，以及默认为当前时间的 timestamp。已命名源指 `Document::path` 上存在的普通文件；最多搜索源所在目录及其父、祖父目录，共三个目录。最近识别的 project folder 提供 `Backup`，否则使用源所在目录。

只读 marker 扫描跳过点开头的隐藏项和非普通文件；同目录按字典序最后一个 MN6 优先于 MNG。MN6 解码后的 kind 必须为 1 或 2；没有 MN6 时，MNG 文件标识 project folder。字典序和点隐藏处理是可移植策略，不依赖原版目录枚举顺序。损坏、过大或超预算 marker 会拒绝，不加载工作区、不生成 thumbnail。读取前核算标记文件的原始大小和解码暂存空间。

已命名备份使用本地时间 `YYYYMMDDhhmmss_original.ext`。冲突后尝试 `1_YYYYMMDDhhmmss_original.ext`，再递增前缀，最多尝试 10000 次。未命名或源文件缺失时必须提供显式目的地，直接使用且不加 timestamp；既存目的地永不覆盖。目的目录须为普通目录。文件发布保持目录和 stage 文件句柄，在 source guard 后核对身份，再原子创建不替换目标的链接。不支持该操作的文件系统安全拒绝；失败可能留下本次创建的空 Backup 目录。

按所选源扩展名调用真实注册 writer。默认 CEL/DGA 与准入图像 writer 复用已有 codec 和 RETAS-resource context；缺 writer、空编码结果或不支持的图像 profile 均拒绝整个操作。尤其不会借此扩大既有 renderer 对非空 Frame 绘制的支持：此类源需要适合的外部 codec，绝不丢弃内容后生成不完整备份。持有的 codec owner 和复制的 registry 在 provider 重入时继续有效。

只有所有几何阶段和编码都准备成功后，才在 guarded live swap 前发布文件。因此此前阶段失败不产生新备份；文件一旦发布，后续取消或 stale failure 会保留它供手工恢复。Paper 不重绑 live path、不改 MRU、不把 live document 标为已保存、不裁剪备份，也不自动扫描恢复。这刻意区别于原版可能忽略 writer failure、临时采用 backup path 或在失败时删除选中文件的行为。

## 证据与检查

PaintMan 6.6.0.0 x86 静态 anchor 为 `435370` defaults、`445020` wrapper、`43E960` 分阶段 solver、`43D660` canvas、`43DD50` resolution、`447BD0`/`61F060`/`638BF0` placement、`43FE40` Adjust mapping，以及 `43BDF0`/`43BFB0` 与 `4CC610` backup discovery。见英文几何分析和PaintMan。公式采用已恢复的千分量化与 half-tie helper 行为，而非分析文档较早的 `round_away` 表述。

专项检查覆盖 defaults、控制范围、全部 canvas anchor 和 Frame placement、七种 raster 位深、typed vector family、Adjust、仅 metadata resolution、floating/history 清理、分配回滚、marker 深度/优先级、live snapshot 备份、CEL/DGA 与准入 PNG resources、冲突和写入失败、codec-owner 重入、modal ownership、目录/stage 替换、真实 CLI alias 与文件保护。验证是静态逆向加本地 macOS headless 执行，未声明原版 Windows、UI、实体数位笔或鼠标控制验证。
