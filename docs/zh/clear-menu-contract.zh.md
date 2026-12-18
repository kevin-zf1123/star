# Clear 菜单合同

`execute_clear_menu` 实现 settled 状态下的 PaintMan Clear 操作，按物理顺序遍历 owner 和 child。它在私有候选上暂存光栅与矢量编辑，依原生顺序绑定历史项，最后发布一个复合命令并刷新一次选区指示。

```cpp
bool can_clear_menu(const DocumentData&, const RegionSelection&,
                    std::uint32_t application_flags) noexcept;
ClearMenuResult execute_clear_menu(Document&,
    const ClearMenuOptions& = {}, std::stop_token = {});
```

`ClearMenuOptions::application_flags` 优先于 Document 设置；后者不存在时采用选区的矢量 flags。`ClearMenuResult` 分别报告 worker 执行、存储变化、历史生成、光栅／矢量历史项数、删除的矢量对象及文档损伤。拒绝、取消和过期操作不报告未发布的效果。

## 目标与选区

默认 query 对应 `45AC30 -> 66E480(view, 0, 1)`，检查原生 registry 中可见、选中且 runtime-operable 的 owner。可见 raster child 在选区 state 非零时使命令可用；此 query 不检查 child 的 selected、busy、scope 或 operability。矢量 application bit 0 清零时，可见 vector child 使用 owner 的 scope marker；bit 0 置位时要求选区 state 非零。

action 独立执行 `66E730`，依物理顺序处理可见、选中且 runtime-operable 的 owner，排除原生 helper family `40000200`、`40000800`、`48040800`。owner 与选区的粗测未命中时跳过 raster owner；application bit 0 置位时也跳过 vector owner。bit 0 置位且选区 state 为零时，在历史和指示刷新前直接返回。

当前 child 的 opacity mode 4 为整个命令选择 AlphaCopy 分支，并将执行限制于当前 owner／child。其他情况下，每个可见且选中的 raster child 都会执行，不检查 child 的 busy、operability、scope 或矢量 category flags。

| State | Raster worker |
|---|---|
| FullPlane (1) | 销毁全部已存储 tile |
| Rectangle (2) | 按 Common DPI 映射 raw rectangle 后清除 |
| Mask / VectorIndicated (3/4) | 按真实 bitmap carrier 与 offscreen DPI 清除 |
| 当前 mode 4 的任意非零 state | 将 bitmap alpha 复制到当前 offscreen |

state 3/4 必须有真实 bitmap backing。mode 4 下，state 1/2 可以按已存储选区矩形构造有界 bitmap。消费选区 cache 的 vector state-4 路径还要求真实 Select208 cache。

## 光栅存储与坐标

设选区框为 `B`、选区原点为 `S`、owner 原点为 `O`，owner 和 child 的 Common DPI 分别为 `Do`、`Dc`，历史绑定范围为：

$$
H = \operatorname{trunc}_{\text{edges}}((B + S - O) D_c / D_o)
    \cap \operatorname{OffscreenRect}.
$$

算术遵循项目 binary64 合同。mask 和 AlphaCopy 的历史绑定与执行使用不同坐标来源。FullPlane worker 销毁全部 tile，但历史仍只绑定已存储矩形 `H`，Undo 仅恢复该范围。

Rectangle Clear 仅当 raw rectangle 覆盖完整的名义 256×256 物理 block 时删除 tile。部分 tile 保留分配；即使逻辑边缘 tile 的全部可见像素已清除也一样。Rectangle Clear 不运行 Optimize。

Mask Clear 使用 `n = trunc(actualDestinationDPI / actualSourceDPI)`。目标 DPI 较低时返回 false 且不清理。其他情况遵循原生 source block、destination block 和有符号回拉除法。Fastest cursor 可跨物理行访问同一分配内的 padding；地址越过实际分配时整批拒绝。访问到一对有 backing 的 block 即报告成功，即使 source bits 全为零。最后 Optimize 映射后的原始请求范围，包括 carrier 之外未被写入的部分。

AlphaCopy 遇到负目标坐标时缩短宽高，并保留原 source origin。有 backing 的零 source block 可以分配目标 cursor，缺失 source block 则跳过。置位 source bit 的 raw 写入如下：

| 深度 | Raw 结果 |
|---|---|
| 1 / 2 / 8 | 1 / 3 / 255 |
| 16 | `0x00ff` |
| 24 | 黑 RGB |
| 32 / 64 | alpha 清零，保留原 RGB |

AlphaCopy 不运行 Optimize，也不贡献普通 raster damage。Normal Clear 对 1/2/8/16 位写零，24/32 位写白 RGB，64 位写 alpha 为零的白 RGB48。Mask 清理遵循逐深度 Optimize；其中 RGB24 检查黑字节，完整与边缘 2-bit block 使用不同透明判断。

## 矢量 worker 与历史

Paint212 owner 在 scope 内，或 application bit 0 置位且选区非零时进入 prelude。进入 prelude 即要求一个 Paint 历史项，即使 category bits `0x300` 为零。prelude 对 vector child 执行一次，物理 raster companion 仍执行。prelude 之外的 generic child 走普通 Pure／Vert worker。Paint generic 路径在每个 Pure child 后 materialize pending Region，prelude 则在所有参与 child 后统一 materialize。Select208 不执行该 Paint materializer。

每个 raster child 在考虑 worker 返回值之前贡献一个历史项。非空 `H` 复制 ROI 并设置 raster-modified latch；空 `H` 保留空历史项，不含 plane snapshot，也不设置 dirty latch。空项的执行、Undo、Redo 都保留原本干净的文档状态。Paint 历史排在同 owner 的 raster 项之后。generic Vert collector 使用一个 VecDraw 项，由真实 Scope 判定是否建立历史。历史窗口纳入 Scope 与新旧 Line damage 范围，使跨越狭窄 Scope 的 Line 仍能完整恢复；这是重建安全扩展，不改变报告的 damage。FullPlane 使用 null vector history ROI。

Pure 和 Vert child 保留独立的拓扑归属。Paint／Select 下仅处理 Line 的普通 Vert 删除使用 Vert deep-release。grouped marked／Full 路径保留原生 grouped 分派；消费 null Region side 的 Vert curve 在发布前拒绝，不替换成普通删除。原生 partial Paint history 仅为 Vert child 复制 LC 引用，不激活其独立 MC backing。重建版本因此完整捕获、清除和重放每个独立 Vert child，包括窗口外的 Line 与孤立 Vertex；Border、Pure 和 Paint 历史仍限定于原 ROI。共享或跨域 Vert ownership 拒绝进入该安全范围。这是现代安全修复，不代表原生 partial-copy 行为。

历史 helper 会触碰每个 eligible owner 入口，包括 raster owner 和不生成历史项的 owner。同一 owner 的 storage-only Clear 保留旧 helper baseline；访问另一个 owner 会改变 baseline，最终返回 current owner 时从其 Clear 后存储捕获。Select208 的显式历史支持仅用于此 Clear helper，不改变已存文件的 operability gate。

所有历史项组成一个外层命令。generic vector 的 storage-only 写入不凭空生成历史项。除 bit-0/state-0 提前返回外，空命令也刷新指示。若原生 materializer 改变几何却返回零 damage，重建版本仅为 partial history 安全保留新旧几何范围，报告的 damage 不变。 partial Paint history 还纳入发生变化的 MC／LC cache 的新旧端点，包括零或倒置 cache，使旧 owner 的清除和新 owner 的复制使用一致的归属范围。

## CLI

```sh
paintman_process input.cel output.cel clear --selection-all --vector-app-flags 769
paintman_process input.cel output.cel clear --selection 10 20 30 40
```

`--layer`、`--plane` 指定当前 pair，包括全局 mode-4 分支。其他 action target 仍由 owner／child 的 selection flags 决定。JSON 报告执行、存储、历史及 raster／vector 项数。既有 `vector-clear` 保持单一 current vector owner 合同。

## 准入与证据

命令要求画稿处于可提交状态。源数据捕获、工作缓冲区、历史快照和指示层刷新共同核算存储和工作量。矢量路径还检查分段长度、记录数、引用次数和子平面数。取消、源变化、拓扑无效或资源分配失败时，丢弃候选并保留原历史及重做分支。

Clear 按确定性的 packed-ID 顺序 materialize pending Region，即页号后接页内槽位。原生 `5C1E10` 按 Region 指针排序，`562DD0` 将 ID 映射为 `pageBase[id >> 5] + 0x68 * (id & 31)`。CEL 不保存跨页地址，而不同页序可能改变分配出的 Region／Face ID。重建顺序保留去重、related Region 抑制、inactive slot 跳过和 live slot 复用，不复现未知的原生堆布局。其他空间拓扑操作继续保留自身的 pointer-order 准入。

vector worker 保留[矢量菜单合同](../vector-paint-menu-contract.md)中的拓扑与原生 pointer-order 边界。默认 query 不包含特殊 LAYP query mode。legacy Temp20000100 构造、访问不归属的原生内存、eligible opaque storage 仍在准入范围之外。

证据来自 PaintMan／rcwCmn 静态反汇编与本地 headless 行为测试。原生锚点包括 query `66E480`、action `66E730`、历史绑定 `449570`、cache helper `44ABA0`、raster mask `5E8700` 和 rcwCmn AlphaCopy。此合同不代表 Windows 进程、真实数位笔、鼠标控制或 UI 验证。
