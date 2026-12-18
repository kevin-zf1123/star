# Level 文档驱动合同

本文是[英文权威合同](../filter-level-document-contract.md)的阅读译本。

## 接口与所有权

```cpp
FilterDriverResult Document::apply_level_filter(const LevelSettings&,
    std::stop_token = {}, const std::string& label = "Level");
FilterPreview Document::capture_filter_preview(FilterKind, std::stop_token = {}) const;
FilterDriverResult FilterPreview::run(const FilterSettings&, bool cached_preview = true,
    std::stop_token = {});
FilterDriverResult Document::commit_filter_preview(FilterPreview&,
    std::stop_token = {}, const std::string& label = "Filter");
```

普通 Level 使用[共享 Document 准备和 typed history 协议](../filter-gaussian-document-contract.md)。每个 preview 持有深复制 artwork baseline 与不可变选区，绑定原 Document，并与副本共享单次 token。调用方串行访问，join worker 后接受，并保持原 Document 存活。每次 run 从 baseline 开始；源过期、同线程重入或异常失败时拒绝私有输出。

Level 在 capture 分配前复制全部四组通道参数。每组要求输入和输出端点在0..255内、`high-low >= 2`，gamma 有限且位于0.1..9.99。输出端点可反向。参数在预绑定前验证，包括 owner 会被跳过的情况。

命令 query 接受可见 owner，family 为 `10000100`、`10000400`、`11000800`、`11001000` 或 `18004000`，current child 有效且至少一个 child marked、可见、可操作。Raster 执行接受其中排除 `10000400` 的四种。该 family 的 Apply/repeat 不执行 Level；Setup 打开 ownerless 纯参数对话框并保留接受的参数。Chart Apply query 禁用；Chart Setup 与 Adjust 消费者保留独立路径。

Owner marked、可见且可操作时执行。可见的 active mode4 child 单独执行，不受自身 mark 或 operability 限制。其他模式按存储顺序遍历 marked visible child，通过 query 后包含 busy 或不可操作 child。Canonical24/32/64位存储执行；1/2/8/16位 child 返回正常 worker false。Common 宽高/深度必须匹配 raster 存储；Common、raster 和 carrier DPI 各自正且有限。

## 通道表与算术

四张新建256项 BYTE 表分别表示 master、red、green、blue。每个最终通道表均为 `master[channel[input]]`，独立于目标深度。[普通表型 worker](../filter-contrast-document-contract.md#byte-tables-and-physical-storage) 提供物理写入、入口00物化、缺块处理及 RGB24 第四字节行为。

线性阶段以原版 high 端点为锚点。中间输入，包括非零 low 端点，使用：

```text
slope = binary64((output_low-output_high) / (low-high))
linear = binary64(binary64(slope * (input-high)) + output_high)
integer = clamp(trunc0(linear), 0, maximum)
```

表项0先设为 `output_low`；1至 `low-1` 使用该端点。`max(1,low)` 至 `high-1` 使用公式，high及以上使用 `output_high`。Gamma 消费整数阶段，先乘存储的归一化常量，再执行 `pow`，再次截断/夹值。BYTE 归一化使用 `0x1.0101010101010p-8`；gamma 指数为 `binary64(1/gamma)`。Gamma1保留整数阶段。

输入范围0..14、输出范围0..58、gamma1时，BYTE输入7映射为28。范围1..15与1..59时，输入1映射为0。这些值依赖 high 锚点与求值顺序。Identity 线性参数下，输入33、gamma `0.42176297553891157` 时，宿主 binary64/libm profile 在乘存储倒数后得到1。

Master输出10..110、red输出255..0、green输出64..64、blue默认时，输入 RGB(40,80,120) 映射为(94,35,57)。64位 worker 读取各 RGB 高 BYTE，写入 `mapped << 8`；RGB 门控检查完整非零 alpha WORD。因此默认参数将 `{0x1234,0x5678,0x9abc,1}` 映射为 `{0x1200,0x5600,0x9a00,1}`。Mode4用组合后的 red 表映射 alpha，清零低 byte 并保留 RGB。Mode5使用普通 alpha 门控。

Raster/DocumentData Level adapter 在64位保留完整 WORD 表域。其共享线性 builder 使用相同锚点和边界顺序，端点乘257；gamma 归一化为 `0x1.0001000100010p-16`。Adjust 渲染使用 BYTE 表及独立的 `mapped*257` writer。

## 选区、恢复与 history

Level 共享 [Contrast worker 谓词和正常结果策略](../filter-contrast-document-contract.md#selection-and-history)。State0/1扫描实际页面。State2–4先将未缩放 bbox 加上 `selection.origin-owner.origin`，再与该页相交。每个目标像素随后以逆向 Common-DPI 坐标 `q=trunc0(pixel*ownerDPI/childDPI)` 检查该矩形；state3/4还检查原 carrier 的 `q-(selection.origin-owner.origin)` 位。Raster 和 carrier DPI 不增加该谓词的比例。早期交集为空时返回正常 false。

正常 false 恢复失败 child 的完整源，包括缺块与物理 padding。前序已完成 child 写入和全部普通 prebinding dirty 保留。正常状态1/2保留 Redo，不新增 history；1219即使 identity 或 binding 窗口为空，也记录一条 typed ROI item。普通 history 使用 child0映射的公共窗口。Cached preparation 不预绑定；接受时使用各 raster child 自己的窗口，对每个 ready 正常结果记录1219。关闭预览保留普通状态与公共窗口策略。回放只影响绑定 ROI，保留 native raster dirty；Save清除这些 dirty。

## 限制与证据

Capture、构表、child扫描、COW、新 backing 和 typed history 共同核算存储和工作量。坐标溢出、无效存储、分配拒绝、取消及过期接受时，完整 live 文档和 history 保持不变。实际准入 RGB24 物理末尾第四字节访问时，在解引用前拒绝完整候选。这些属于现代安全和资源策略。

静态目标为 PaintMan6.6.0.0 x86 与 rcwCmn6.5.8.0。PaintMan 第1017126–1017174行显示四个新 holder 和显式 BYTE 参数（`664A40 -> 6645A0(...,0)`），第1016930–1016945行定义 BYTE 分配，第881430–881466行定义 `master[channel]` 组合（`614C00`），第1017194–1017215行定义共享备份/worker/恢复。High锚点 helper `605E60` 位于855803–855833行；BYTE 和 WORD gamma 分支都乘存储的倒数常量。Query与纯参数分支独立于 Chart 和 Adjust 绑定。

`tests/filter_level_document_contracts.cpp` 覆盖通道组合、线性端点、gamma、WORD目标上的BYTE写入、物理RGB24副作用、稀疏backing、正常失败、mixed DPI、cached/普通history、参数拒绝、分配拒绝、冻结参数、过期token、取消及累计限额。MainWindow 将普通 direct/setup/repeat 接受路由到 Document 协议；采样视觉预览保留 Raster adapter。原版执行、MSVCRT `__CIpow` 最后位一致性、x87环境一致性、视觉 parity、其他版本、Windows和实体输入不在这些证据范围内。
