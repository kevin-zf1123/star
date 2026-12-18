# Fit Camera Frame

`Document::fit_camera_frame` 依据首个 Frame root 的变换后 child 边界及纸张留白调整页面。它移动并裁剪全部准入 root，结算浮动内容，清除选择指示和历史，并发布已修改的文档。[英文原文](../fit-camera-frame-contract.md)为权威合同。

## API 与 CLI

```cpp
// retas/document_geometry.hpp 与 Document 中的声明。
bool can_fit_camera_frame(const DocumentData&) noexcept;
std::optional<Rect> fit_camera_frame_target(
    const DocumentData&, std::stop_token stop = {});

class Document {
public:
    DocumentGeometryOutcome fit_camera_frame(
        bool confirmed = true, std::stop_token stop = {});
};
```

只要存在 exact family `0x40001000` 的 root，query 就启用；它只检查 family 是否存在，child、可见性、锁定、选择、像素及几何准入由执行阶段处理。没有 Frame 时，target helper 返回 `nullopt`。它按存储顺序选择首个 Frame，即使该 root 没有 child。选中载荷 opaque 或损坏时拒绝执行，不转向后续 Frame。

生产 CLI 接受原生公开命令 `CEL_FITCAMERAFRAME`（40092/local1013）及 alias `fit-camera-frame`：

```sh
paintman_process input.cel output.dga CEL_FITCAMERAFRAME
paintman_process input.cel output.cel fit-camera-frame --geometry-confirm 0
```

唯一命令选项是 `--geometry-confirm 0|1`；显式 headless 执行默认使用 1。输入输出为 CEL/DGA。CLI 完整准备并编码候选后才原子替换输出；参数错误、不支持的几何、取消或准备失败均保留既存输出。无操作或拒绝确认仍允许显式保存未修改的候选。独立输入字节保持不变。

JSON 使用几何命令字段：`operation`、`geometry_changed`、`metadata_changed`、`floating_settled`、`modified_before_save`、`history_added`、`can_undo`、`can_redo`、target x/y/width/height，以及最终 width/height/DPI。接受 Fit 后 `history_added=0`，两个历史方向均清空。`target` 保留计算出的 world rectangle；结果页面从 `(0,0)` 开始。

## 目标计算

对首个 Frame 中满足 `(family & 0xf000) != 0` 的每个 child，Fit 从已有[Frame 几何](../frame-move-contract.md)获得四个整数角点。支持的 typed child 为 Origin `0x40001008` 和 Camera `0x40002008`。当前框尺寸来自 BaseInfo Lengths 4/5。Camera 使用本地存储中心；Origin 将 BaseInfo Lengths 2/3 按 document DPI 投影后减去 Frame root 偏移。几何使用 raw scale 和 angle，包括 Origin 存储的 scalar；序列化 Origin point 只是 getter cache。

旋转和缩放在本地坐标中计算，角点先截断到有符号像素，再求并集、加 root XY。Fit 合并非空整数 AABB，加 Frame root cached XY，然后减去 Lengths 6–9 中的左/上留白并加右/下留白。留白转换遵循原生有符号 Length 运算与 `rtDouble2Int`。空或零面积 child 不改变零并集：结果是 Frame root 位置向四边留白扩展，不回退到整页。隐藏 child 同样参与。

仅比较 target 宽高与当前页面尺寸。相同尺寸在结算浮动内容、清除指示、修改几何、dirty 或 history 前返回，即使 target 原点不同。拒绝确认也保留 live document。Target helper 只计算几何，不修改文档。

## 修改与所有权

接受尺寸变化后，操作准备私有文档及冻结的 selection/floating source，结算普通浮动内容，清除活动 typed vector indication marks 和全局 latch。随后对全部准入 root 按存储顺序执行两个完整循环，不按可见性、锁定、选择或当前索引筛选：

1. 若非零，按 `delta=(-target.x,-target.y)` 移动。普通 raster、vector 和 Text root 先依据**旧页面尺寸**执行原生扩容校正；raster 的负边界按整 tile 补齐，vector cache 扩容同时按 padding 移动 raw geometry。Frame root 则直接执行 SetPoint 行为，不走普通扩容。
2. 用 `[0,0,target.width,target.height] - postMoveRootXY` 裁剪每个 root。Fit 把同一本地矩形传给 vector pool、cache/material、Border 和普通 child。Child 各条边分别按 `childDPI/rootDPI` 截断。普通 root 的 cached XY 归零；Frame/Text root 保留移动后的 XY。Frame/Text child 只替换 common dimensions，包括合法零尺寸，保留 child XY、position 与 specific bytes。

Fit 使用[文档几何合同](../document-geometry-contract.md)列出的 typed root、raster 位深和几何 worker，同时准入纯元数据 Adjust owner `0x40000200` 及 child `0x40000010`，保留滤镜 payload 与运行时表。它的 vector local crop 与已有 Image Size/Trim adapter 分别定义。底层移动 helper 绕过交互 LYMV 的 eligibility，不把附属 temporary layer 当作 artwork 移动。

已加载的 Frame root 使用原生 runtime suppression=0。每次 Frame move 使 document origin 增加 delta；crop 临时调用 SetPoint(0)，随后直接恢复 cached root XY，保留 origin 副作用。Wrapper 最后再加一次 delta。因此，对全部 Frame root，包括首个目标 root 之外的 Frame：

```text
finalOrigin = pixels(oldOrigin, oldDPI) - sum(oldFrameXY) + delta
finalFrameXY = oldFrameXY + delta
```

该公式概括成功路径；实现仍保留各阶段的检查运算与 Length 转换。它将 page Lengths 0/1 与 round-trip Lengths 14/15 写成未改变 document DPI 下的像素单位，并规范化 origin Lengths 2/3。当前框 Lengths 4/5、frame mode、document DPI、dialog DPI、scale、margins、insets 及其他无关字段不变。Frame mode 0 不会把当前框尺寸或 origin 改成页面尺寸或中心。

几何成功后，selection carrier 在新页面尺寸/DPI 下变空，浮动内容清除，两个历史方向清空，文档修改计数增加。附属 temporary carrier 与 paint-history binding 失效，供后续重建。发布前核对 source generation、raw document/selection backing、indication 状态/偏好及附属 carrier 的 identity/generation。独占 Transform、Frame Move、Vanishing Move 或 Text Preview 会话拒绝该操作。

## 限制与证据

Fit 不使用 Image Size dialog 的 64–20000 像素限制。重建执行要求 target 尺寸为正、能转换为原始坐标、像素数可表示，并满足有符号坐标运算、有限的受支持 Frame 参数及已有 typed geometry 准入。Raster child 必须有正存储尺寸；纯元数据 Frame/Text 和 vector child 可截断为零。准备阶段检查存储和工作量，指示层、移动及裁切共用累计计数。错误不会发布部分 live geometry。这是重建策略：原版 family resize 失败后可能保留部分修改。

静态证据来自英文几何分析和PaintMan 6.6.0.0 x86 ASM：`443130` 的目标、确认、两轮修改及 metadata；`61F0E0` 的 child 并集；`636240` 的变换角点；`440260`/`4401B0` 的 floating/indication 前置处理；`61FD20`/`61FD70` 的旧页面扩容；`61EFD0`/`61E9B0` 的 Frame move；`455CD0` 的 local crop；`620690`、`61EE50`、`62B5E0`、`62E240`、`630BA0` 的 family worker；`63B8D0` 的 Frame/Text child 尺寸，以及 `43C430`/`44ECF0`/`44ABA0` 的 transient/history 收尾。

专项检查覆盖首匹配与空并集、隐藏/旋转/Origin child、仅宽高相等的无操作、拒绝确认、七种 raw raster 位深、混合 DPI、七类 typed vector owner 与 cache 状态、material/extension 几何、多 Frame origin 回调、history/floating/indication 清理、分配失败、过期状态、真实 CLI alias 及 CEL/DGA 重开。证据是静态恢复与本地 macOS headless 执行；原版运行、UI/dialog 警告、Windows、实体数位笔及鼠标控制验证不属于本次交付。
