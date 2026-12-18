# Move Plane

Move Plane 将首个 PaintMono/PaintGrad owner 当前平面的选区内容传送到最后一个符合条件的非当前平面。Headless API 与 CEL/DGA CLI 对应 public `EDIT_MOVEPLANE`（40077）、local9012。本文是[英文权威合同](../move-plane-contract.md)的中文镜像。

## API 与选择

```cpp
#include "retas/move_plane.hpp"

bool can_move_plane(const DocumentData&, const RegionSelection&) noexcept;
MovePlaneOutcome Document::move_plane(std::stop_token stop = {});
```

Query 要求选区状态非零、当前 owner 的 exact family 为 `0x11000800` 或 `0x11001000`，且当前 plane 存在并非 base raster `0x10000001`。Opaque 对象禁用 typed query。可见性、锁定、编辑标记、选区范围和 companion 是否存在均独立于该 query。

执行选择首个符合这两个 exact family 的 root，不依赖 document 当前 owner 或其 query 结果。它捕获所有 family 含 `0x03000000` 位的 child；当前 child 为源，最后一个符合条件的非当前 child 为目标。任一捕获缺失均为安全 typed 错误。支持的 raster child family 为十六进制 `11110001`、`11110002`、`11410001`、`12100001`、`12400001`、`11210001`、`11220001`、`11240001`，准入1/2/8/16/24/32/64七种 normal canonical 深度。

执行先结算普通 floating 内容并清除活动矢量 indication marks，保留结算后的选区、current 索引及应用剪贴板。选区已清除、没有匹配 owner 或交集为空时，返回 `handled=true`、`performed=false`，保留已完成的前置阶段。成功传送返回 owner/source/destination 索引、捕获 raster item 数量与共享历史矩形。无效存储、不支持的几何、独占 modal 所有权、取消及源状态过期均在候选发布前抛出异常。

## 捕获与传送

Worker 用 `selection.origin - owner.xy` 平移选区范围，再与 owner 的逻辑矩形求交。每个私有 raster capture 初始为空，使用原 child 的深度和 DPI。普通 Paint/Line capture 使用 owner 宽高；DrawLine subtype `0x00200000` 使用 owner 宽高乘 `trunc(childDPI / ownerDPI)`。捕获语义保留源 common flags/color/density/origin，mode 则由 family 构造器提供1或5，不复制 live alpha-edit mode4。

原当前 offscreen 通过原生 `CopyAll` 填充 working capture。仅当宽、高和深度匹配时复制物理 tile 字节，不比较 DPI；不匹配是原生 no-op。整平面传送与最终当前平面恢复使用同一规则。

| 选区状态 | Payload 与源剩余内容 |
| --- | --- |
| 1，整平面 | CopyAll working capture 到目标 capture，然后销毁所有 working blocks。 |
| 2，矩形 | 将裁剪后的 owner 矩形按当前 child DPI / owner DPI 映射，逐边截断；Copy(flag1) 到目标 capture，再从 working capture 清除该矩形。 |
| 3或4，位图 | 执行相同矩形复制，再从目标 capture 清除 mask 零覆盖，从 working capture 清除 mask 一覆盖。 |

状态2–4在原当前 plane 的 mode 为5时，对目标 capture 额外执行 `ChangeWhiteToTrans`。该 helper 仅影响深度32；整平面状态绕过它。跨深度 Copy 使用原生 packed32 getter/setter，包括灰度权重 `(R + 4G + 2B) / 7`、8位 coverage 到 RGB24 的反转，以及 BYTE 乘257展开为 WORD 通道。同深度复制保留 raw bits 与稀疏 cursor 行为。

位图传送使用实际 mask carrier DPI 与整数 destination/carrier 比率。目标 DPI 低于 carrier DPI 时绕过 mask 写入及 cleanup。已有零 mask block 使用逐像素匹配，缺失 block 进入零匹配的 clear-rectangle 路径。Cleanup 对触及的目标 blocks 执行 Optimize，不依赖是否写入匹配位。若缩放后的原生 cursor 会越出所锁 backing，则拒绝整个候选；仍处于 backing 内的跨行写入及逻辑页边缘 padding 保留原生行为。

## 最终写回与历史

目标 capture 合成到原目标上。其物理 block extent 包含已分配零块，并裁到逻辑 raster 尺寸。Worker 通过两次存储的 binary64 运算，将 extent 边缘转到 owner 单位再转回 child 单位，左上 floor、右下 ceil；保留原 source 起点，使用取整后的目标尺寸。因此，即使 source/destination child DPI 相等，child DPI 与 owner DPI 不同时仍可能移动或扩大请求。

Capture 保留目标 child 的 DPI，所以本命令进入 `63EF00` 的同 child DPI 分支。深度32/64使用 packed32 CommonCopy3 blend，并消费原目标的 white-key mode。深度1/2/8/16/24使用原生临时复制、旧目标合成及最终复制规则，包括缺失16位样本的零默认值、非对齐2位 code1 归零。Density 字段不衰减此次传送。随后当前 plane 通过 CopyAll 接收已清理的 working capture。

一个 typed raster history item 包含全部 eligible 原 plane，包括未改动和空 ROI 的条目。每项都将同一个**原选区 bounds 加 selection origin**与该 plane offscreen 求交；历史矩形既不是裁剪后的 owner 矩形，也不按 plane DPI 映射。即使写入落在记录 ROI 之外，也保留这个原生行为。Undo/redo 交换 raster region，保留随后修改的 common metadata。所有捕获平面均置 native raster dirty latch；成功传送即使内容未变也把 document 标脏。Floating 结算保留其独立前置历史项。

重建在私有候选中准备数据、选区前置阶段及历史，发布前核对源身份和状态，并检查暂存空间和工作量是否溢出。尺寸须为正且可转换为原始坐标，逻辑像素数须可表示。未知/opaque 存储、非 canonical 通道顺序、损坏 backing 和不安全原生算术均拒绝。原版未检查指针/索引失败与异常时的部分发布不属于此安全合同。

## CLI

```sh
paintman_process input.cel output.dga move-plane --selection-all
paintman_process input.cel output.cel EDIT_MOVEPLANE --selection 10 20 30 40
```

`--layer`、`--plane` 修改 current 索引并保留既有标记，影响 query 与选定 owner 的当前 child；执行仍选择首个匹配 owner。Selection flags 可省略：没有 live 选区时得到 handled/no-transfer 结果。此 CLI adapter 不提供 bitmap 输入，状态3/4通过 Document API 使用。

CLI 完成编码后原子替换输出。JSON 报告 `operation`、`query_enabled`、`handled`、`performed`、`raster_items`、`history_recorded`。显式保存遵守现有 canonical storage Optimize 策略。

## 静态依据与验证边界

Move Plane 后端及 PaintMan6.6.0.0 x86 导出汇编确定 query `45AC30`、dispatch `46B240`、capture `673B90`、worker `673E30`、wrapper `6748D0`。Factory `63B280`、reset `63C010/63C1A0`、initialize `63ED70` 和 copy `60D840` 确定捕获几何及 mode。最终 `63EF00` 使用 `61FB30/61F8A0` 与 `5EAC70`；`44C4E0` 绑定共享矩形 raster history。Worker 的 `var_78` 在调用 `455EA0` 前已被 selection owner 覆盖，所以该 helper 加的是 selection origin，并非将早先的应用 flag 解释为指针。

`rcwCmn` 的 CopyAll、各深度 Copy/CommonCopy、ChangeWhiteToTrans 及 AreaMask transfer提供叶子行为。专项 headless 测试覆盖 query/execute 差异、捕获顺序、选区状态、七深度及跨深度组合、Copy mismatch、DPI 舍入、稀疏 mask、typed history、floating prelude、拒绝和实际 CLI。原版执行、Windows、实体笔、鼠标控制及 UI/UX 验证不在该证据内，UI 菜单接线独立。
