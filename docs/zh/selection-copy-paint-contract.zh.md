# PaintMono COPY 合同

```cpp
struct SelectionCopyOptions { std::int32_t copy_paint_and_line{1}; };
auto packet = document.copy_selection(SelectionCopyOptions{1}, {});
```

[COPY coordinator](../selection-copy-contract.md) 准入 canonical PaintMono `11000800` 和 Gray `11001000`。普通 raster child 保留七深度 raw COPY 与 live full clone；新增 no-live PaintMono 合成检查首个 exact-family 主线 offscreen；通过门控后，在 white-key、选区 mask 前折入已复制 paint。不切两侧源、不加历史，UI 常驻剪贴板与系统适配见[工作流合同](selection-clipboard-workflow-contract.zh.md)。

原 `copy_selection(stop = {})` 使用默认偏好1。options 重载要求显式第二个 stop 参数，保留原有 `copy_selection({})` 调用；options 在准备前按值冻结。signed int32 偏好任意非零（含负值）均启用合成。这是显式 core 参数，不新增 PFF owner，UI 持久化该偏好。

## 准入与门控

| Owner | Child family |
| --- | --- |
| General/Select/RasterIndicator | 保留 `10000001` 证书。 |
| PaintMono `11000800` | `10000001`、paint `12100001`、main line `11110002`。 |
| Gray `11001000` | `10000001`、paint `12100001`、main line `11110001`。 |

既有 canonical metadata、physical tile、factory WH、source witness 和资源要求不变。普通复制覆盖七种实际深度。特殊合成要求：无 live；exact owner11000800、primary12100001、偏好非零；源 child 中首个 exact11110002 存在且 visible/unselected。首项隐藏/已选不会继续寻找后项。

合成允许七深 primary 和有限正 DPI，投影后的四边须为 signed32；companion 为七种 canonical 实际深度之一，WH 等于 owner，Common/offscreen 内部一致，自身 DPI 可为不同的有限正值。raw request 为 `selection.bounds + selection.origin - owner.rawXY`。FullPlane 与 partial 使用同一 raw rect 合成，FullPlane primary 仍物理 CopyAll。companion 的 DPI、raw/typed XY、浓度、mode、固定色均不参与采样；busy/runtime-operable 不新增门控。多个 selected owner 可使原本 unselected companion 同时作为独立 child 复制，合成仍检查原 source marker。

四条 raw 请求边先按 primaryDPI/ownerDPI 投影并向零截断。低于32位 primary 使用限制于该请求的原生三 pass destination-format terminal；高位深 CommonCopy3 将负 destination 归零时不推进 source cursor。非法 companion backing 原子拒绝；x87/native runtime 对照保持独立。

## 载荷与物理存储

| 状态 | 顺序 |
| --- | --- |
| FullPlane1 | Primary physical CopyAll → companion fold；无 white-key/mask。 |
| Rectangle2 | Primary raw Copy → fold → actual32 primary mode5 white-key。 |
| Mask3/VectorIndicated4 | Primary raw Copy → fold → actual32 primary mode5 white-key → forward mask/Optimize。 |

fold 沿 `5EAC70` high-depth terminal：CommonCopy3、Blend、baseColor0、forceSource0、whiteSkip1。只遍历 companion present 块，先建立 destination 可写 backing，再检查 alpha/white；A0/white 块仍可物化 destination，missing 块不物化。当前非负同 XY 证书没有额外 terminal 块。

companion depth1/2/8 的零 tint 不改变像素，但 present 块仍可新增透明白 backing。16/24/32/64 先 Get32BitColorFast；byte alpha0 或 RGB 白色跳过，actual64 丢失各 WORD 低 byte 后进入既有 native Blend helper，不消费 companion Common 材质。

程序控制值：primary32 白/A128 + black/A128 → RGBA `(85,85,85,192)`；primary64 白/A8080 + 采样后 black/A80 → RGB `551D`、A `C080`；companion64 `(12AB,56CD,9AEF,80FF)` 覆盖 primary A0 → `(1212,5656,9A9A,8080)`。这些值可区分先 white-key 再合成的错误顺序。

partial mask 在合成后执行并可 Optimize 删除透明块；FullPlane/Rectangle 保留 skipped companion 新增的 backing。raw CopyAll/COW 保留 primary A0 RGB 与 edge padding。最终 packet 图块独立于两侧源。

## Live、consumer 与预算

live PaintMono/Gray 克隆全部 raw child，含 hidden/unselected，不应用偏好或重新合成。Common full clone、field14 默认、current/selected 归一、raw frame/XY、忽略 delta/target 和 producer-relative provenance 沿既有合同；原 live identity、时钟、selection、indication、history 不变。

显式 foreign packet importer 按 receiver 重算 FloatingKind；单一合格 PaintMono packet 在 receiver 有对应 owner 时为 PaintMono，否则为 General。import、content-selection 与最终落层沿既有 foreign 合同；同文档与外来目标解析见[工作流合同](selection-clipboard-workflow-contract.zh.md)。

raw 准备、companion 查找/present 遍历、新 destination/COW、key/mask/Optimize、最终物理深复制及一次 no-live 指示尾刷共同核算存储和工作量。metadata/map 容量在分配前预留；fold COW/初始化和最终复制按物理 byte 计 work，行/块检查取消。source witness 与最终 no-throw 发布在失败时保留较新状态、Redo、selection 和原始存档 identity。普通 dirty/history 不变；ExactRaw 仍取决于尾刷是否改变持久标记。

静态权威及逐项 ASM 锚点见[英文合同](../selection-copy-paint-contract.md)：PrefInfo.CopyPaintAndLine、672300 两个 materialization 分支、43A690/60DC60 ordinal0、61F770 raw rect/DPI、5EAC70 terminal，以及 rcwCmn CommonCopy3 的裁剪/采样/backing/Blend/terminal。数值控制仅独立计算，没有执行原版。

macOS arm64 focused 验证：PaintMono COPY156项、原 COPY277项、相关 CTest16/16全部通过（186.61秒），并重建实际 `paintman_process` C++ consumer；命令见[英文合同](../selection-copy-paint-contract.md#live-cloning-consumers-and-limits)。

控制覆盖全部选区状态与精确32/64合成顺序、七深companion、16灰/24黑正采样、A0/white/tint0 backing、256末端无额外块、首项/偏好门控、多owner child计数、companion Common独立性、primary padding/latent RGB、foreign最终落层、live不重复合成、Mono/Gray普通七深、旧bare`{}`调用兼容、allocator递送时options按值冻结、非法/证书外源拒绝、分配失败、fold/末次深复制取消及累计storage/work上限。另检查本轮Markdown链接与三台账marker。不执行原版、Windows、真实设备、鼠标控制、UI/系统剪贴板或打印机验证。
