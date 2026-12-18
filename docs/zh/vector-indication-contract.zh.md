# 矢量指示状态与 worker

```cpp
struct VectorIndicationUpdate {
    DocumentData data;
    bool active{}, redraw{};
};
VectorIndicationUpdate prepare_vector_indication_clear(
    const DocumentData&, bool active, std::stop_token stop = {});
VectorIndicationUpdate prepare_vector_indication_refresh(
    const DocumentData&, bool active, const RegionSelection&,
    std::uint32_t application_flags, double actual_carrier_dpi,
    std::stop_token stop = {});
bool Document::clear_vector_indications(std::stop_token stop = {});
bool Document::refresh_vector_indications(
    double actual_carrier_dpi, std::stop_token stop = {});
```

这些 headless worker 管理原版 `Doc+284` 和 MC、Face、Ruler、Shape record 的 `0x10000` mark bit。prepare 函数返回私有画稿候选。`active` 为操作后的全局指示状态，`redraw` 为旧全局状态与本轮新命中的逻辑或；即使残留 primitive 或 summary marker，两者也可以不同。

显式 Document 方法同时发布候选与全局状态。刷新优先使用当前可选的 application vector flags，否则使用 `region_selection.vector_flags`。两个方法保留选区、浮动内容、附属临时层、普通画稿 dirty 状态及双向历史栈。`set_region_selection` 仍是原始 setter；命令 adapter 可用这些方法显式控制原版清理／刷新顺序。

## 按门控清理

全局指示状态不活动时，所有 marker 均保持不变。活动状态只遍历画稿主层表；owner marker 非零，且带 vector bit `0x20000000` 或属于精确 Shape/Ruler family 时，才进入清理 worker。owner 的 visible、selected、busy 和 runtime operability 不参与此阶段门控。不支持的 raster owner 保留 marker。最终全局状态为 false。

| Owner | 访问 child 的条件 | 清除的 primitive mark | Summary 结果 |
| --- | --- | --- | --- |
| Line、Vert-Line、temporary Line、Paint/Select | child summary 非零，且 child 为 Line 或 Face plane | 仅该 child LC 链中的 MC，或 Face 链中的 Face | 已访问 child summary 和 owner summary 归零 |
| Shape/Ruler | child summary 非零 | 仅该 child extension 链中的 record | child summary 保留，owner summary 归零 |

访问链之外的池 record 保留 flags。Face 清理保留边界 MC mark。清理 owner 时不再根据残留 child summary 重算其 marker。已知但 opaque 的矢量封装，或不安全的已消费引用，会使私有候选被拒绝。

## 刷新准入与标记

刷新先清理，然后在选区为 Cleared 或 application bit 0 置位时结束。否则先统计满足 `selected && visible && !busy` 的 owner，计数发生在 family 和 operability 筛选之前。候选 owner 还必须具有 `common.runtime_operable` 才进入 worker。候选数为一时，child 要求 visible 且 selected；其他计数只要求 visible。child busy 和 child operability 不参与刷新门控。

普通矢量 owner 使用以下 application bit：

| Bits | 谓词与被标记 record |
| --- | --- |
| `0x100` 和 `0x10` | 分别测试每个 MC；`0x10` 优先于 `0x20` |
| `0x100` 和 `0x20`，没有 `0x10` | 测试完整 LC，再标记其成员 |
| `0x200` | 测试每个 Face Region，标记命中 Face |
| `0x100` 和 `0x40` | 测试每个 Face Region，标记满足条件的 outer/hole MC |
| `0x4` | 要求全部几何命中，而非任意几何 |

逐 MC 查询先执行其 LC 保存的 bbox gate，即使 FullPlane 的未配置 scope bounds 为零也如此。完整 LC 的 FullPlane 查询绕过几何。Face 边界标记要求 MC 拥有存活 LC，且 LC 所属 Line plane 的 selected 非零；该 Line plane 可以隐藏。边界标记也设置这个 Line plane 的 summary。即使边界没有可标记 MC，Face 谓词命中仍设置自己的 plane、owner 和全局 summary。

Shape/Ruler 要求 application bit `0x400`，只有 bit `0x4` 改变几何谓词；它们标记 extension record，保留 MC/Face flags。Ruler 查询完整 LC。Shape 使用 `Shape.region` 第一个 Face 指针所指 Face 的 Region；第一个 Face 不存在或为负空指针时，回退到 `Shape.line`。两种来源均不存在的 Shape 不命中，包括 FullPlane。未配置的 Ruler 查询即使 LC 为空也成功；有配置的查询会安全拒绝原版的不安全空指针解引用。

命中时以 OR 设置 primitive mark，并把命中 plane 和 owner summary 设为一。未命中保留所有旧 primitive 和 summary 字段。新的全局状态只反映本轮实际谓词命中，与这些残留字段独立。

## 选区坐标与拓扑 DPI

FullPlane 为未配置状态。Rectangle bounds 的每条边在对应轴上使用 `(bounds edge + selection origin - owner origin) * 16`。Mask 与 VectorIndicated 通过[冻结 Line 选区 packet](../../include/retas/vector_line_selection.hpp)消费实际不可变位图和显式 carrier DPI。state4 的 indication cache 是独立对象，不替代该位图。

位图选区的 bbox 和原点映射使用 `document DPI / carrier DPI * 16`。Face stencil 使用第二个比例 `Region topology-owner DPI / carrier DPI`。普通 Paint/Select Region 从独立 Border 取得此 DPI；Shape Region 根据目标 `Face.region`，从所属 Shape plane 或独立 Border 取得。采样步长也使用 topology-owner DPI。FullPlane 和 rectangle 谓词不消费该 DPI。

stencil 支持相互独立的 selection、geometry 比例 4 或 16。bbox clip 保留 selection 比例；geometry matrix 在整数像素平移前，对 `-mapped_origin / geometry_scale` 向零截断。当 document/carrier DPI 均为 144，raw square 从 `(16,16)` 到 `(48,48)`，mask 只有 `(2,2)` 时，topology DPI 2304 命中，topology DPI 576 不命中。未传入显式 geometry scale 的已有内部调用方保留相同比例准入，并拒绝 fractional transfer。

## Runtime operability

`CommonElement::runtime_operable` 对应原版 `CElement+1C`，独立于五个持久化 common flags。新建元素默认为 true。PaintMan CEL 加载根据 owner family 推导该值，再传播给加载的 child。非零 family 为 `11000800`、`11001000`、`21200000`、`18004000`、`40001000`、`40020000`、`40000200`、`10008000` 和 `10000100`。因此加载后的 Line/Vert-Line、Select、Shape 和 Ruler owner 不参与此刷新，但全局清理仍可访问它们。该字段和全局指示状态属于运行时数据，不增加 CEL 字段。公开 C++ 对象布局已改变，消费者需要重新构建。

## 失败、限额与集成边界

矢量来源共同核算存储和工作量。各区段、子平面和引用列表必须符合长度或计数字段的范围。位图尺寸和像素数必须可表示。不支持的比例、不安全引用、被消费的 opaque 封装、被消费的无效 DPI、资源耗尽或已观察到取消，都会在发布前抛错。

Document adapter 捕获 generation、选区、application flags、浮动 identity，以及拥有的 metadata/vector 字节，在不抛异常的候选 swap 前检查实时 receiver。分配期间送达的较新选区保留并使旧候选失效。调用方须串行化结构修改和借用 raster/mask 写入；这些方法不为并发 public 字段修改或结构性 allocator 重入提供同步。

## 选区命令与历史

没有浮动内容时，`Document::select_region` 一起准备新选区及其全局指示刷新。它使用 live application flags，缺省时回退到此前选区的 flags，而不是采用传入候选的 flags。每次准入调用记录一个仅选区历史项，包括相同结果。普通画稿 dirty 状态不变，但持久化的 primitive mark 和 owner/plane summary 可以变化。

未配对的 `RegionSelectionEdit` Undo/Redo 先恢复保存的选区覆盖与载体绑定，再按当前画稿和偏好重算指示。[选区载体规则](selection-carrier-contract.zh.md)将保存的 state4 规范化为 Mask，丢弃缓存，并在尺寸相同时保留 live DPI。state0 回放仍在 live 全局 gate 活动时清除旧指示。gate 不活动时保留残留 mark 和 summary；bit0 在清除旧活动指示后抑制新命中。

私有候选把原版恢复前清理和恢复后刷新合为一次发布。来源捕获拥有 metadata 和 vector 字节。历史分配、来源检查和 modal 准入检查均在历史、选区、mark 或全局 latch 发布前完成。文本预览若在分配期间取得文档所有权，即使没有推进 document generation，也会使发布失效。分配失败或较新的选区、application flag、latch 保留实时双向历史，不发布旧候选。

浮动位移历史在回放保存的选区时也刷新指示。原版 mode2 拥有浮动 delta，配套 Select 项拥有此次刷新。Undo 先恢复 delta 再回放 Select；Redo 先回放 Select 再恢复 delta。重建版私下准备两个结果，在最终来源和 modal 检查之后，一起发布 delta、选区、mark 和全局 latch。指示 worker 根据 remainder 和恢复后的选区工作，与浮动 delta 独立。载体 DPI、state4 规范化和当前偏好遵循相同选区规则，包括首次 Undo 懒捕获的 Cleared opposite 选区。

配对的 raster/selection 历史保留显式的已准备存储策略，跳过此次指示刷新。本合同的自动刷新覆盖独立选区发布、未配对的仅选区回放，以及浮动位移回放中的选区部分。实时浮动捕获遵循下文的先转移再尾刷顺序。浮动结算、typed content-history 项和颜色 primitive 命令发布各有独立顺序。原始选区赋值仍与刷新独立。位图颜色 producer 使用[独立合同](../vector-color-bitmap-selection-contract.md)。

## 实时浮动捕获

```cpp
FloatingCapture prepare_live_floating_capture(
    const DocumentData&, const RegionSelection&, bool indication_active,
    std::stop_token stop = {});
```

此入口先消费已有 primitive 和 plane mark，再对 remainder 恰好刷新一次。结果 `indication_active` 是新的全局 latch，`indication_redraw` 是旧 latch 与本轮新命中的逻辑或。空捕获也返回刷新后的 remainder。双参数 `prepare_floating_capture` 是独立的便捷入口：先从不活动 latch 执行选择工具激活，再走同样的转移与尾刷。激活保留不活动清理 gate 跳过的标记。携带实时状态的调用方使用显式入口。

`Document::begin_floating_selection_move` 保留工具的 state 非零准入，并使用当前 application flags。来源剪出、payload、选区和尾刷 mark/latch 一起发布。历史组包含 Select、有序的源内容 item 和可选的 Float。没有 payload 的捕获仍保留已准入 Paint 源 item；没有源 item 时只记录 Select。已有 floater 记录 Select 和位移历史。最终历史分配、source/witness 检查和 modal 准入均在发布前完成。Paint 源绑定及回放使用 [Paint 浮动捕获](floating-paint-capture-contract.zh.md)描述的持久 manager；每项 Paint 回放在 typed 内容与基线镜像完成后刷新 live 指示。

捕获在筛选可见 owner 之前统计全部 selected owner。普通 Vert child 使用 `bit0 ? active selection : plane summary`，对象标记转移不要求当前 Line category bit。FullPlane 通过此 gate 后复制全部 LC，LC 链为空也成功。部分转移在 LC 谓词准入时成功，包括没有产生新曲线的 trim。Paint212 在对象模式使用 owner-summary gate，并使用自身 `0x100/0x200` 分类；成功由底层 Face/LC worker 判定。Ruler/Shape 要求 plane summary 和被标记的 extension record，独立于 `0x400`、bit0 和选区 state。光栅转移要求活动选区，成功不取决于 payload alpha 或块是否存在。

Paint212 源绑定独立于 payload 成功。visible、selected 且 runtime-operable 的 owner 在以下条件进入绑定前置分支：bit0 模式具有活动选区且与 owner frame 存在正面积交集，或对象模式具有 owner summary。对象模式可以在选区 frame 之外绑定。owner/child busy 和 child operability 不增加绑定门。一旦准入，即使两个 category bit 都关闭、没有合格 child，或底层 worker 返回 false，`source_history` 仍为 true。Select208 保留独立捕获行为。当前 capture API 表示原版默认 LAYP 模式，没有表示 current-owner/current-child 限制或临时 Paint20000100 carrier 的参数。

低层入口可以消费 state0 的矢量标记；Tool 方法不提供独立命令层的 begin 准入。普通矢量 payload 的 live frame 先合并每个 owner 可见 LC 与 Face-Region 的缓存 raw bounds，再将合并后的各边除16向零截断、加 owner origin，最后与原选区 frame 合并。`capture_frame` 保留原矩形。原版 extension frame 路径存在不安全的类型/布局边界；Ruler/Shape 保留已有选区 frame，不宣称已恢复几何 frame oracle。

独立 capture 入口与尾刷共同核算存储和工作量，metadata 计费，COW 光栅 backing 和不可变原始文件 witness 保持共享。Document 捕获与递归历史回放则另行共同核算存储，并冻结源 backing 用于发布检查。`FloatingCapture` 和 `Document` 的 C++ 布局要求消费者重新构建；CEL/DGA/PFF 格式不变。Command 捕获、Finalize typed-history 回放、结算顺序、剪贴板 copy-worker 语义和工具激活路由仍具有独立的集成边界。

## 证据与验证

静态证据为PaintMan 6.6.0 PaintMan Win32：全局清理 `4401B0`、刷新 `615390`、普通清理 `62DD70` 及 `645170`/`646DA0`、MC/LC/Face 查询 `5C8F80`/`5C94E0`/`5C8FF0`、边界 mark `5A1C80`/`59CFD0`、Shape/Ruler 查询 `5C90B0`/`5C9130`、extension 清理 `6396D0`/`639940`、Region DPI 与几何映射 `5C8078` 至 `5C81FA`、构造器 `60D370`，以及带 family 表 `4346C0` 的加载 `620ED0`。

选区回放使用第 882849 行的 `6159B0`、第 882880-882885 行的清理调用，以及 `44AA70`/`44AAB0` 在第 120416-120418、120442-120444 行的尾部 `615390` 调用。全局清理的不活动 gate 位于第 103697-103699 行；刷新的先清理、state0 和当前 flag gate 位于第 882260-882272 行。

浮动位移 Undo `61D720` 和 Redo `61D870` 位于第 895167-895366 行，其 mode2 分支恢复保存的 delta 字段；第 869058-869069 行的预览 setter `60D8C0` 仅写入点。工具在第 590657-590695 行依次追加 Select 和 Float2。组合 Undo `44EA30` 在第 127432-127445 行逆序访问，Redo `44EA60` 在第 127465-127481 行正序访问；配套 Select 项提供指示刷新。

捕获静态锚点为第893248-893274行的 Tool 准入 `61C430`、第1041036-1041059行的 `672300` 无条件尾刷，以及第590657-590716行的 Tool Select/group 发布。Vert plane 准入与 FullPlane 成功位于第1040201-1040274行；部分转移谓词成功位于第785149-785169、785397-785431行。Paint 成功为第786522-786605行的 Face/LC 删除 worker 逻辑或；extension record gate 位于第943473-943489、943882-943894行。普通 payload frame 使用第892169-892200行的 `61B790` 及 `644FF0`、`646CC0`。

Paint 源绑定使用第1039279-1039286行的 `672813`：先设置 owner latch，再检查 category。底层 false 结果在第1040637-1040642行到达 `673750`；latch 与非空 history 参数仍在第1040708-1040776行选择 `450B10`/`450C30` 并追加。绑定在第131579-131586行调用 source owner 的修改 hook，独立于 public history commit。

行为测试使用独立 marker 字面量和完整编码 CEL 比较，覆盖普通 alias、候选计数、隐藏且 selected 的边界 plane、extension 优先级／空指针、实际 mask 与 DPI、加载／新建 operability、附属 carrier，以及分配送达的失败、取消和过期选区。共享 Region 与位图颜色套件覆盖默认 stencil 消费方。

`paintman_selection_indication_history_contracts` 覆盖实际独立选区发布、反选、形态学和光栅颜色命令、按当前偏好的 Undo/Redo、同尺寸 live 载体 DPI、state4 规范化、global/owner/orphan gate、paired raster 排除及 CEL 重开。浮动位移案例使用实际光栅 payload 和独立矢量 owner，比较恢复后的 delta、选区和 mark。实时捕获案例覆盖选区外标记、空捕获尾刷发布、state0 转移、当前分类 gate、加载/新建 operability、缓存 payload frame 和大幅面 COW backing。Select、选区 Undo/Redo、浮动位移 Undo/Redo 及成功/空捕获的分配扫描在失败、modal 所有权变化、较新选区、flags、latch，以及最终历史分配处 metadata 变化后，比较当前状态与包含浮动状态的实际可执行历史。

```sh
cmake --build build/macos-arm64 --target PaintMan paintman_selection_indication_history_contracts paintman_vector_indication_contracts paintman_vector_region_probe_contracts paintman_selection_vector_color_contracts paintman_selection_target_contracts paintman_floating_contracts paintman_document_history_contracts paintman_native_cel_interop_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(selection_indication_history|vector_indication|vector_region_probe|selection_vector_color|selection_target|floating|document_history|native_cel_interop)_contracts$'
```

证据结合原版代码静态分析与本地 core 执行。原版运行时、Windows、鼠标控制和实体笔验证不在此范围。


Command捕获、常驻COPY/CUT、原生目标结算、typed内容回放及生产选择菜单已接共享协调器。普通finalizer无统一尾刷；选择命令刷新最终结果，VecDraw/VecPaint回放在内容后刷新，Ruler/Shape保留独立回放。无live Clear粗略未命中仍尾刷，保持state2/3。 See [工作流合同](selection-clipboard-workflow-contract.zh.md).

Paint212 的 materializer-only 空 damage 历史采用[工作流合同](selection-clipboard-workflow-contract.zh.md)说明的有界非 NULL footprint 修复。实际矢量移动也包括 owner XY 不变的缓存扩容；Undo 和 Redo 均在内容恢复后刷新。
