# CutFolder 根引用 manager

英文权威：[CutFolder root reference manager](../cut-folder-root-manager-contract.md)。

```cpp
class CutFolderRootManager {
public:
    CutFolderRoot* acquire(const std::filesystem::path& metadata,
        const CutFolderRootLoadSettings&, std::stop_token stop = {});
    CutFolderRoot* acquire(const std::filesystem::path& metadata,
        const CutFolderRootLoadSettings&, CelFolderBudget&,
        std::stop_token stop = {});
    bool release(CutFolderRoot*&, std::stop_token stop = {});
    std::uint32_t references(const CutFolderRoot*) const noexcept;
    std::size_t size() const noexcept;
    void close(std::stop_token stop = {});
};
```

Manager 按顺序持有 heap 上的 [CutFolder 根](cut-folder-root-load-contract.zh.md)。每次成功 acquire 授予一个显式引用并返回地址稳定的借用指针；复制指针不改变计数。调用方用 release 平衡成功 acquire，或在全部借用结束后显式 Close manager，并同步 manager、root、budget 和文件系统访问。

Vector 扩容或移除其他根时，根地址保持稳定。借用方可以修改 metadata、Save，以及操作[持久子目录](cut-folder-children-contract.zh.md)，由 manager 负责根的 move、Close 和析构。Manager 不可复制或移动，析构释放内存但不 I/O；dirty 根 metadata 和待写 CF06 需要显式 release/Close 才能发布。

## Acquire 与身份

Acquire 将输入 metadata 转成绝对 host 路径拼写。查找按 acquire 插入顺序，将请求与每个根当前 `archive_path()` 比较。Portable adapter 对 ASCII 大小写折叠并删除末尾 generic host slash，保留 `.`/`..` 和路径拼写，不 canonicalize 文件身份或解析 Shell alias；该分隔符映射与 child identity 相同。原版 RCFilePath equality 删除末尾反斜杠并执行 narrow 不区分大小写比较。

命中增加计数、返回同一根，保留 live metadata、model binding、待写状态和 child owner，跳过新的 load settings 及根/model/child 加载。因此首轮加载后请求文件缺失或损坏仍可命中；授予引用前仍检查路径、取消和查找资源准入。

未命中使用[已有根 loader](cut-folder-root-load-contract.zh.md)，随后追加 count1 的新 owner。容器容量在加载前准备；失败不发布 cache entry 或新引用，已经完成的 model-thumbnail 源图写入保留 loader 的正常副作用。只有未命中时，loader 才校验并冻结 settings。

MNG 加载绑定同 stem MN6 target。Manager 允许重复 target，并取首个匹配项：

| 调用 | 返回 owner | References | Cached archive target |
| --- | --- | --- | --- |
| acquire `R/shot.mng` | A | A=1 | `R/shot.mn6` |
| 再 acquire `R/shot.mng` | B | A=1, B=1 | 两者均为 `R/shot.mn6` |
| acquire `R/shot.mn6` | A | A=2, B=1 | 不变 |

第三次调用不要求 MN6 文件存在。A 最后一次 release 后，相同 MN6 请求可命中 B。Manager 不按目录合并根，也不去重 target。

## Release 与显式关闭

Release 按 root 指针身份查找。已识别引用的计数大于1时，减计数并清空调用方该指针。Count1 时先调用根 Close，保存 dirty 根 metadata 后关闭 child；只有 Close 成功，才移除 entry 并清空调用方指针。两种已识别 release 均返回 true；null 或外来 live 指针返回 false 并保持原值。

Close 失败保留 entry、count1 和调用方指针，供后续重试；已成功的 Root Save 和 child 移除保持完成。这是现代安全策略：原版最后 release 先减到0再析构，无法安全重试抛异常的析构。最后 release 后传入 stale pointer、把未计数指针副本当成另一个引用，或在 manager 生命周期外访问根，均违反借用合同。

Manager Close 按插入顺序处理所有 entry，不看引用数。每个 owner 完成后移除；失败保留失败和后续 owner 及其计数。成功关闭使全部未释放借用指针失效；空 manager 可重新 acquire。Acquire、release 和关闭修改前，以及嵌套 loader/child 处理点均检查取消；后续取消保留已完成文件发布或移除。

## 限制与 headless 命令

键转换、查找比较、内存分配、容器增长和未命中时的根加载共用工作量和存储计数。`CelFolderBudget&` 重载支持跨调用累计，默认获取从新计数开始。主机路径拒绝内嵌 NUL。根数量和正引用计数须能写入有符号 32 位字段。参见[资源计量](resource-accounting-contract.zh.md)。

```sh
paintman_process /work/CUT/cut.mn6 - cut-root-cache \
  --model-root 'C:\CUT' --cf6-image-extension tga \
  --root-cache-expand 0 1 \
  --root-cache-acquire /work/CUT/cut.mn6 \
  --root-cache-release 0 --root-cache-expand 1 1 \
  --root-cache-release 1 \
  --mn6-label-hex 4c4f --mn6-label-hex 4b4559 --mn6-label-hex 494e42 \
  --mn6-label-hex 53504543 --mn6-label-hex 5041494e54 --mn6-label-hex 4658 \
  --mn6-label-hex 4247 --mn6-label-hex 434845434b --mn6-label-hex 43414d
```

`cut-root-cache` 接受 root-load settings，要求 output `-`。它先 acquire 输入得到 lease0，再按参数顺序执行三种 action flag。每次成功 acquire 均追加 lease index，命中也如此。Release 消费 live lease；expand 使用 live lease、mask 和 child options。CLI release 缺失或已消费 lease 属输入错误；最终 manager Close 发布剩余 owner。

JSON 缓冲到最终 Close 成功后才输出。各 stage 报告 action、lease index、稳定的会话 owner identity、该 lease 剩余引用、根数量和 child 数量。已释放 lease 报 references0/children0，其他 live lease 仍可引用该 owner；先前 owner 移除后，新 owner 获得新会话身份。失败抑制 JSON，但保留先前文件副作用。各阶段报告的字段独立于图像和元数据的大小。Child 数量直接汇总四组长度，不构造借用 view。全部 acquire/load/expand 共用一个 budget；其他命令拒绝这些 action flag。

## 静态依据与边界

PaintMan6.6.0.0 x86 保存 ASM `4CCB90`（332331–332515）给出有序 acquire、加引用、未命中加载及失败传播；`4C5050`（319263–319282）读取 cached MN6 target，MNG 加载在330943–330965赋值；`4CAF10→4CAE80`（329470–329568）给出按身份 release 和清 wrapper root 字段。rcwCmn 保存 ASM60180–60240及59080–59158给出原版 equality。

原版 `4A8690` browser wrapper 在 manager 查找前执行 type/existence gate，还可能先做目录准入。本显式路径 manager 覆盖内部 acquire/release；其命中保证不描述 wrapper 先前的准入副作用。原版 atexit cleanup（`929650→4CAE40`，329436–329462）只释放 cache record，不关闭根。重建的显式关闭与内存清理属于现代所有权策略。

`paintman_cut_folder_root_manager_contracts` 检查共享身份/状态、命中忽略 settings、重复 MNG target、首匹配移除、指针清空、最后 release 发布、失败重试、关闭顺序、预算、取消、放弃状态及实际 headless CLI。Catalog 输出执行、native Shell/alias provider 和 GUI 路由保持独立范围。证据来自原版静态 ASM 和重建 headless 执行；原版运行、Windows、UI、鼠标和真实数位笔行为未验证。
