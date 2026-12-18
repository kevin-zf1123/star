# 单文档 SWF 导出合同

本文是 [Single-document SWF export contract](../swf-export-contract.md) 的中文阅读镜像，英文为权威合同。`include/retas/swf_export.hpp` 的 `can_export_swf` / `encode_swf` 及实际 `swf-export` CLI 实现 GAP-F03/N18 的完整非 UI 单文档路线。依据为 PaintMan 6.6.0.0 x86 静态 ASM：serializer 后端与矢量材质后端。

## 根与舞台

按保存顺序选择首个可见 exact Line 根 `0x22100000` 或 Paint 根 `0x21200000`。Temp、Vert-Line、Select、Shape 和 raster 根不匹配。已选根没有输出 shape 时仍产生白底单帧电影，不回退到后续根；没有匹配根才返回空字节。选区、marked、busy、opacity 及当前 layer/plane 不选择内容。

舞台使用 BaseInfo DPI 换算文档纸张尺寸并扣除四边留白，不使用 EPS 内容框或摄像机 frame。令 `px(i)` 为 `base.lengths[i]` 按 `base.dpi` 的原版 `RCLength::GetAsPixel`：

```text
L = px(6); T = px(7); R = px(0) - px(8); B = px(1) - px(9)
S = 1440 / (owner DPI * 16)
origin16 = ((owner.x - L) << 4, (owner.y - T) << 4)
stage = trunc(((R - L) << 4) * S), trunc(((B - T) << 4) * S)
point = trunc(wrap_i32(raw point + origin16) * S)
```

DWORD 加减及移位显式回绕。坐标向零截断，Length 换算使用其独立的原版舍入规则。电影头的 RECT 固定为 **16 位**，不取最小位宽。现代准入要求宽、高均在 `1..32767` twip，避免原版不检查截位产生负坐标。shape 框来自 LC/Face outer 的正保存框并独立变换，不要求落在舞台内。

## 电影与几何

文件使用固定 21 字节 `FWS` v4 头、小端总长、固定舞台 RECT、零小数 FPS、整数 FPS 12 和帧数一。tag 保留 child 顺序：白底 SetBackgroundColor(9)，每个非空 DefineShape3(32) 后接 PlaceObject2(26)，最后 ShowFrame(1)、End(0)。PlaceObject2 只有 `02`、depth、character ID，没有 MATRIX；坐标已在 shape 内变换。depth 从一开始，仅发布 shape 时递增。正 raw 框但没有任何 edge 仍消耗 character ID；空 raw 框不消耗。每次 encode 独立计数，恢复正常完整导出的编号，不继承原版异常后的全局残留。

可见 Pure/Vert Line 四 alias `0x21110001`、`0x21120001`、`0x21210001`、`0x21220001` 和 Paint 两 alias `0x22100001`、`0x22100002` 输出，其他 child family 跳过。非空 LC 建立 Move 与 line style；首 Model 的 fixed-width 位或按物理顺序求 raw Scale 平均决定半宽，再加倍、乘 S、截断。完整 u32 width 与完整 packed Color32 为去重 key，输出 width 保留低 16 位。Color32 取每个 WORD 的高 byte；源 alpha 参与去重，但 stroke 输出 alpha 固定 255。

SC 端点和二次控制 Q 先量化再分类。`Model.flags & 1` 选择直线；否则量化 Q 等于任一端点时降为直线，直线两端相同则无 edge。二次边写 `Q-prior`、`end-Q`，不转为 cubic。非零 selector（包括负值）正序，零逆序。每个 LC 仅一次 Move，后续 Model 用自身方向起点计算相对量而不补 Move，保留原版不连续成员的行为。

Paint 第一遍按当前 child 的 Face 列表建立 style，solid bit1 优先，其次 gradient bit2；solid 按完整 Color32 去重并保留 alpha，gradient 按 descriptor 身份去重。第二遍按 `Border.models` 保存顺序遍历。每侧经 Loop、parent Region 找到首个属于当前 child 的 Face：side0 对应 FillStyle0，side1 对应 FillStyle1。两侧 style 相同则跳过 Model，不同才 Move 并正向输出。texture bit4 令 style 为零；原版直接导出路线没有 bitmap texture writer，因此可能只留下 ID 空洞而不输出 shape。未知载入偶数 flags 若有 gradient 位但 low nibble 不为二，没有保存 material pointer，拒绝而不将 codec 的零标量当作 pool ID 零。未知载入奇数 Face flags 若低 nibble 不为一，进入 solid 分支时使用 codec 零初始化的颜色。

Gradient 保留 stop 顺序，只按 `flags & 1` 选择 linear `0x10` 或 radial `0x12`，不重新解释未知 low nibble。stop 的 WORD 颜色使用 `/257`，不同于 solid/stroke 的高 byte；ratio 为 `trunc(Float32 position * 255)` 后取低 byte，不 clamp。保留最多 255 个 stop，与恢复的 byte 字段一致；超过八个 stop、范围外 ratio 及异常材质 flags 属于原版 raw 序列化行为，不宣称标准 SWF4 播放器接受。

Linear 两轴 scale 均为轴长乘 S /32768，平移点为回绕后算术右移一位的中点。Radial X scale 为轴长乘 S /16384，Y 再乘保存 minor ratio，平移到保存起点。轴长用回绕 i32 差，角度先各端点转 double 再相减，并落为 Float32 degree。Scale、Rotate、Transfer 后 MATRIX 顺序为 m11、m22、m21、m12、Tx、Ty，前四项转 fixed16.16；HasScale 与 HasRotate 固定置位，包括零系数。

Shape RECT、Move、MATRIX 的位宽为 magnitude bit width 加 sign 位，负二次幂也保留额外位；edge 至少两位。style count 达到 255 时写 `FF + UI16`，顺序为首次创建顺序。

## 接口、发布与安全

```cpp
bool can_export_swf(const DocumentData&) noexcept;
Bytes encode_swf(const DocumentData&, std::stop_token = {});
```

```sh
build/macos-arm64/paintman_process input.cel output.swf swf-export
build/macos-arm64/paintman_process input.dga output.SWF swf-export
```

CLI 不接受选项，扩展名须为 `.swf`（不区分大小写），拒绝输入输出等价文件（含 hardlink），JSON 返回 `operation`、`generated`、`bytes`。没有根时保留已有输出，也不新建文件；有根但几何空时原子替换为完整空白电影。全部生成后才原子发布，错误或取消保留旧输出。局部 RAII 与原子发布是现代安全策略，不模拟原版 `wb` 截断及半发布 tag 残留。

编码不修改源内容、preview、cache、稀疏 H、dirty、selection 或 Undo/Redo；调用期间并发修改源不在所有权合同内。没有 raster/texture 图像解压。

解码前检查图层和子平面区段、子平面和对象池计数，以及几何、边界、子平面和渐变引用的每次出现。H 不分配空洞。所有 Gradation 的 stop（包括未输出描述符）须全档独占且引用存在，避免载入时互相改写 intrusive node 链；这是现代安全准入，不是原版显式拒绝门。原始 stop 节点不是 fresh pointer wrapper，重复引用可能成环，未输出描述符也可能改写已输出链。写入时按 32 位字段检查输出长度并累计工作量。样式索引最多 15 位，边增量最多 17 位，RECT、Move、MATRIX 值最多 31 位。实际消费的无效引用、非有限数、无效 DPI、无 node 的可变宽度、NULL Paint side 链或实际扫描到的 NULL Face、预算耗尽均拒绝；首个匹配 Face 之后的未扫描尾部不被消费。Gradient descriptor/node 仅读所需字段，不逐次复制未使用 suffix。

重建采用显式 binary64 运算边界与平台 libm，未建立 x87/transcendental 临界量化一致性，也没有原版 runtime golden 或 SWF player 渲染对照。Score 独立全列时间轴与 raw label CEL 复用见[Score SWF 合同](../score-swf-export-contract.md)。[CutFolder 直接通道合同](../cut-folder-swf-export-contract.md)定义无 cache 的 CF06 序列路线。fresh package已接metadata/model binding clone、原始SXF与关联TSF；Score过滤已接package；ScoreImage、QAction/dialog仍保留。

## 静态锚点与验证

PaintMan Win32：正常单文档段1075024–1075076；舞台1072207–1072371；BaseInfo 留白框93960–94061及838959–838977；owner origin95120–95142；点/框变换1071701–1071805；Line1073286–1073888；Paint1073896–1074631；路径1072379–1072653；gradient1072660–1073101；固定头1353921–1354102；Shape3构造1348549–1348690；tag framing1356770–1356840；record1346124–1346277及1347158–1347265；位宽1355810–1355910。正常 caller 背景实参为 `0xFFFFFF`，旧 serializer 文档中的 `0xFFFF` 示例不对应本 caller。stop 本体链接为671214–671216、673044–673071，SWF 以 next 遍历为1072811–1072814。

Focused core 与实际生产 CLI 用独立整文件字面量检查直线/逆向/二次边、raw 宽度、六 alias、solid/linear/radial、未知 flags、child 顺序、style 去重和 ID 空洞；并覆盖纸张留白、不同文档/owner DPI、有符号 origin、DWORD 回绕、无根与空白输出差异、源/history 保留、实际消费的无效引用、资源边界以及 CEL/DGA CLI 输出失败保护。

```sh
cmake --build build/macos-arm64 --target paintman_swf_export_contracts paintman_swf_export_cli_contracts paintman_process -j 8
ctest --test-dir build/macos-arm64 -R '^paintman_swf_export(_cli)?_contracts$' --output-on-failure
```

仅执行重建程序的 macOS CPU core/CLI 检查，不执行原版、Windows、真实数位笔、鼠标控制、UI automation 或设备验证。

2026-10-24 的指定 macOS arm64 targets 构建通过。最终 SWF core 为837项（0.09s），实际生产 CLI 为1257项（5.28s），总5.38s；相关 EPS core855项（0.16s）、实际CLI1356项（6.13s）也通过。独立代码与静态合同审核已关闭 suffix复制、intrusive stop、载入Face和台账问题。两个7 MiB padding材料分配哨兵证明无逐次suffix复制，重复及未输出共享stop在拥有式解码前拒绝；wire、长tag/style count、stop count、展开预算、失败发布及既有Redo均有行为检查。本文、英文和受影响file-workflow双语文档的本地链接均可解析。
