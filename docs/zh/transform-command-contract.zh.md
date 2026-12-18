# 浮动 Transform 命令

公开 Transform 命令适配器把 PaintMan 的四个选区变换命令接入文档拥有的 `FloatingTransformSession`，分别报告命令识别、本地查询状态、捕获结果及已接受历史。[英文原文](../transform-command-contract.md)为权威合同；payload 准入和重放继续遵循[浮动变换合同](../floating-transform-contract.md)。

## API 与命令标识

声明位于 `retas/floating_transform.hpp` 和 `retas/document.hpp`：

```cpp
std::optional<FloatingTransformCommand>
floating_transform_command(std::string_view name) noexcept;
int query_floating_transform_command(const Document&) noexcept;
FloatingTransformCommandResult Document::execute_floating_transform_command(
    FloatingTransformCommand command, std::uint64_t origin = 0,
    std::stop_token stop = {});
```

| Public ID | 原生命令名 | CLI alias | Local ID / operation flag |
| --- | --- | --- | --- |
| 40084 | `EDIT_TRANSFORM_SCALING` | `transform-scale` | 9016 / 2 |
| 40085 | `EDIT_TRANSFORM_ROTATE` | `transform-rotate` | 9017 / 4 |
| 40087 | `EDIT_TRANSFORM_REVERSE_H` | `transform-reverse-horizontal` | 9018 / `0x10` |
| 40082 | `EDIT_TRANSFORM_REVERSE_V` | `transform-reverse-vertical` | 9019 / `0x20` |

本地 CELW query 在 region-selection state 非零或 vector-indication latch 已设置，且当前 plane 的 opacity mode 不为 4 时返回 1（可用），否则返回 2（禁用）。重建接口在当前 owner/plane 缺失或 opaque 时安全禁用。查询只检查选择和当前 plane 状态，不探测像素可用性或捕获 profile。仅有既存浮动内容不会绕过选择查询门限。

执行按已识别命令分派，不依赖 query 结果。正常返回的 `handled=true` 包括 `NoSelection`、`NoUsablePayload` 和重建实现的 `Unsupported` profile 结果；未知 enum 返回 `handled=false` 且不修改状态。异常向调用方传播。`begin` 仅在新捕获时有值；`session_active` 表示返回时状态；`state_changed` 比较本次分派前后的文档 generation。`outcome` 分别报告接受、内容变化和公共历史；`records` 统计保留的本地变换记录，包含初始记录。调用方须分别检查这些字段，判断实际完成的工作。

## 会话转换

新 Scale/Rotate 按指定模式开始会话并保留调用方 `origin`。显式 preview/release 准备工作；Accept 发布一条 compound history，Cancel 恢复捕获。新水平或垂直 Reverse 则依次 Begin、释放一次反转并立即 Accept。

已有会话收到相同 Scale/Rotate 模式时立即返回，保留待定数值 preview、generation 和 records。不同模式或任意 Reverse 会依据最近已释放的 live bounds 加 delta 重建轴对齐四角，丢弃待定数值 packet 而不释放它，保留最近已释放的 pivot，并清零 angle 和缩放 crossing bits。模式切换不追加记录。已有会话中的 Reverse 追加一条反转，保留先前 Scale/Rotate 模式及活动会话，等待显式 Accept 或 Cancel。

例如，已释放的两像素 payload 即使存在尚未释放的两倍宽度 preview，Reverse 后仍为两像素宽，只增加一条反转记录；再次选择当前 Scale 模式则保留该两倍宽度 preview。这些命令转换与直接操作 packet 的 `switch_floating_transform_operation`、`reverse_floating_transform` API 不同，后两者继续遵循原有合同。

Begin 准备期间拒绝所有已知命令，包括同步分配回调重入。模式切换和活动反转先准备、验证私有候选，再发布；分配失败、过期所有权或取消使本次操作不发布。新 Reverse 由 Begin、Reverse、Accept 顺序组成：Begin 一旦成功，后续失败可能保留活动会话，供重试或 Cancel，不会自动回滚整个命令。完成的 `NoUsablePayload` 捕获保留既有 source-cut/indication-tail 语义，不产生会话或历史。

## CLI

原生命令名和 alias 均支持 CEL/DGA 输入输出：

```sh
paintman_process input.cel output.cel EDIT_TRANSFORM_REVERSE_H --selection-all
paintman_process input.cel output.dga transform-scale --selection 1 1 2 2 --transform-scale 2 2 1 1
paintman_process input.cel output.cel EDIT_TRANSFORM_ROTATE --selection-all --transform-rotate 90 1 1
```

Scale/Rotate 要求至少一个显式、有序的 `--transform-scale`、`--transform-rotate` 或 `--transform-reverse` 步骤。每步在释放数值 packet 前先分派对应命令，因此模式切换使用重建的已释放四角。连续旋转累加有符号 int32 度数；缩放或反转步骤重置这一旋转段。缩放因子必须有限且为正数。CLI 在全部步骤后接受一次。Reverse 命令立即执行单次反转，拒绝额外 transform 步骤。

`--selection x y width height` 和 `--selection-all` 创建选择 carrier；两者都未指定时，命令正常报告 `NoSelection`。可选 `--layer`/`--plane` 设置当前目标，同时保留其他已标记源；未提供目标选项时，保留文件中的当前索引与源标记。捕获 profile 不支持时 CLI 报错。已接受操作、`NoSelection` 或 `NoUsablePayload` 在完成编码后原子替换输出；失败保护既存输出，独立输入文件保持不变。保存 `NoUsablePayload` 结果可能持久化已完成的捕获剪切。

JSON 报告 `operation`、`handled`、`query_state`、`begin`、`state_changed`、`changed`、`history` 和 `records`。`state_changed` 描述初次命令分派；存在最终 Accept 时，`changed` 和 `history` 描述该接受结果。通用 `transform` 操作仍是独立的显式释放流程。

## 范围与证据

准入仍限本地 General、normal、同 DPI 的 32/64-bit raster payload；适配器未扩展 foreign、vector、ruler、多 DPI 或 topology 支持。Qt 控制器为四条命令提供数值对话框、独立中心点拖动和指针坐标映射。原版 Windows 执行尚未验证。最近已释放 pivot 的策略用于当前 headless 数值 preview 接口，不表示已复刻原版独立 pivot-drag producer。整页 MIRROR/ROTATE 遵循独立的[页面命令合同](../page-command-contract.md)。

PaintMan 6.6.0.0 x86 静态证据见Transform 后端分析与PaintMan 反汇编：`40B400` 公开分派、`45B242`/`43B280` 本地 query、`465200` 命令生命周期、`617550` 已释放四角重建、`617FD0` helper 快照、`61A810` 反转、`5771C0`/`573EC0` 模式恢复及 `61C6F0` 接受。原版 `617550` 只写 service corners；独立 pivot drag 通过 `453B80` 写 service pivot。

专项测试覆盖 query/Handled 分离、会话转换、32/64-bit 反转的 literal 像素、选择边界、Undo/Redo、准备期重入、分配失败恢复及真实 native/friendly CLI alias；既有 transform core/CLI 测试覆盖 payload kernel 与历史。本验证是在静态证据基础上执行重建 macOS headless 程序，未运行原版、UI、Windows、实体数位笔或鼠标控制验证。
