# 整页变换与 GrayView 命令

这些 headless 命令提供两条独立原生工作流：整页几何变换和单个伴随平面的呈现标志变更。本文是[英文权威合同](../page-command-contract.md)的中文镜像；对话框、viewport 控件和现有 UI 菜单接线是独立消费者。

## 整页变换

`Document::transform_page(kind, stop, label)` 的28/29/30/31分别为水平镜像、垂直镜像、向左四分之一转及向右四分之一转。几何、稀疏样本、矢量/材质和逆向历史见[文档几何合同](../document-geometry-contract.md#batch-page-transformations)。CLI 在 CEL/DGA 输入输出上接受：

| Kind | CLI | 原生拼写 | 兼容拼写 |
| --- | --- | --- | --- |
| 28 | `mirror-horizontal` | `CEL_MIRRER_HORZ` | `MIRROR_H` |
| 29 | `mirror-vertical` | `CEL_MIRRER_VERT` | `MIRROR_V` |
| 30 | `rotate-left` | `CEL_ROTATE_LEFT` | `ROTATE_LEFT` |
| 31 | `rotate-right` | `CEL_ROTATE_RIGHT` | `ROTATE_RIGHT` |

```sh
paintman_process input.cel output.dga CEL_ROTATE_LEFT
```

命令不接受目标专用选项，沿已有原生 family worker 处理全部准入 root，包括隐藏 root；不要求当前 layer/plane。旋转交换页面尺寸。源位深、通道位、owner 几何、Frame/Text 特例及矢量材质遵守各 worker 合同。这与捕获并变换浮动选区内容的 TRNS 分属不同路线。

worker 先结算已有浮动内容，记录选择加逆向整页几何，最后原子发布完整候选。后续 root 不受支持、取消或准备错误均不发布 live 文档。CLI 完成变换和编码后才原子替换文件，JSON 返回接受的命令拼写、最终宽高和 `history_recorded`。现有 UI 的 raster-only 菜单循环不是这些 CLI alias 的消费者。

## GrayView 查询与缓存执行

```cpp
#include "retas/gray_view.hpp"

GrayViewQuery query_gray_view(const DocumentData&) noexcept;
bool Document::execute_gray_view(std::uint32_t token);
```

`GrayViewQuery` 返回原生状态1（可用）、5（可用且checked）或2（不可用），以及下一次执行token和可选layer/plane索引。它查找首个exact `0x11001000` owner，再取该owner首个Line `0x11110001`与Color `0x12100001`。current使用该owner的current-plane索引，不依赖document current-layer、owner可见/锁定/选择或child选择标记。

令L/C为上述两个companion，按以下顺序选择：

| 条件 | 目标 |
| --- | --- |
| current等于L | C |
| 否则current等于C | L |
| 否则L存在 | L |
| 否则 | C |

指针相等包括null；L缺失而current为null时走第一行。目标缺失则禁用。首个matching owner为空时，不继续寻找后续owner。typed重建还对opaque owner/target禁用。

| 目标 | 当前flags[1] | Query状态 | Token | 写入值 |
| --- | --- | --- | --- | --- |
| Line | 0 | 1 | `0x101` | `0x100` |
| Line | 任意非0 | 5 | `0x201` | 0 |
| Color | 0 | 1 | `0x102` | `0x100` |
| Color | 任意非0 | 5 | `0x202` | 0 |

执行接受四个token及禁用token0。它重新解析首matching owner/companion，但直接使用缓存token而不重做query。因此current-plane随后改变不会重定向已经接受的token。目标缺失/opaque安全返回不变，其他token拒绝。存在目标时，即使写入值相等也推进document generation；返回bool表示值是否改变。

GrayView覆盖整个 `Common.flags[1]` 整数。原生 `CPlane+0x28` 对应这个持久字段：0为隐藏，1与`0x100`进入相同普通渲染分支，不做luma转换或像素重写。操作保留current索引、选区、普通floating载荷、dirty计数、visibility dirty latch及两向history。已有独占Text/Frame/Vanishing/FloatingTransform会话通过Document所有权门禁拒绝执行；普通待结算floating不会被结算。

该标志可以序列化，但命令自身不把document标脏，并可能使ExactRaw不再可用。显式CEL/DGA保存会写入新值；仅按dirty决定的关闭策略可能不保存。原生raster-content history回放保留随后更改的呈现状态。

## GrayView CLI

```sh
paintman_process input.cel output.cel gray-view
paintman_process input.cel output.cel CEL_GRAYVIEW
```

CLI查询一次，执行token并显式写CEL/DGA；不要求目标参数，也不因未标脏而跳过保存。JSON含 `operation`、`query_state`、十进制整数`token`、`changed`、`modified`、`history_recorded`。不可用query保存未改变候选并报告 `changed=false`。

## 依据与验证边界

PaintMan6.6.0.0 x86静态分派明确整页public IDs40208–40211、local1007–1010、wrapper `4427F0/442960`、全root worker `43D1D0/43D4A0`及`[Select,DocModify]`历史；与local9016–9019的TRNS命令不同。几何后端依据给出数值及family规则。

GrayView public40094/local6021使用`47BDE0` query、`47C050` execute（PaintMan Win32202160–202510）；Common读写868809–868828及868895–868914绑定flags[1]字段。普通raster renderer950927–950936及Grad owner917234–917240按其真值分派，不将`0x100`解释为灰度转换。

专项测试覆盖query表、null与重复companion、缓存token、原生flag持久化、实际合成、dirty/redo、modal/opaque拒绝及真实CLI。整页CLI测试覆盖七深度、四个原生方向、隐藏root、无当前目标、全部alias、DGA及后续不支持root的拒绝；既有整页core测试覆盖逆历史、稀疏分配、Frame/Text和矢量/材质几何。验证是静态证据下的重建macOS headless执行；未运行原版、UI/UX、Windows、实体数位笔或鼠标控制。[TRNS公开命令适配器](transform-command-contract.zh.md)使用独立的query、会话及CLI合同。[Fit Camera Frame](fit-camera-frame-contract.zh.md)定义独立的页面适配流程。[Paper Setting](paper-setting-contract.zh.md)定义组合的canvas/resolution/placement及备份流程。[Move Plane](move-plane-contract.zh.md)定义独立的选区传送与raster history流程。
