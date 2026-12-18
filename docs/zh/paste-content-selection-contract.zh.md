# 按粘贴内容生成选区

```cpp
enum class PasteSelection { SourceFrame, Content };

// Document 成员重载；FloatingPreviewValidator 是 Document 的别名。
bool Document::paste_foreign_floating(const FloatingSelection&,
    const std::string& label, PasteSelection,
    const FloatingPreviewValidator& validate = {},
    const FloatingTarget* target = nullptr);
bool Document::paste_targeted_floating(const FloatingSelection&, FloatingTarget,
    const std::string& label, PasteSelection,
    const FloatingPreviewValidator& validate = {});

RegionSelection prepare_paste_content_selection(const DocumentData&,
    const FloatingSelection&, const RegionSelection& carrier = {});
```

`PasteSelection::Content` 从准备完成的浮动 helper 生成新位图选区。`SourceFrame` 选择导入的 capture 矩形，也是未指定策略的重载所采用的策略。独立剪贴板函数通过 `shrink_selection` 提供相同选择；载体重载保留现有选区表面。未指定载体时，尺寸解析为目标页面尺寸。

## 导入和 helper 准备

导入先深克隆 payload、重定位页外 frame、重标 DPI，再根据接收文档解析浮动 kind 和可选目标。内容选区在这些步骤之后执行。独立 helper 要求已规范化的外部 payload、零 delta，且没有本地来源映射。它保留浮动 payload、capture frame 和 tight bounds。

kind 1 和 3 使用普通合成 32 位 helper；kind 2 使用独立 Paint 和 Line 32 位 helper。存储覆盖页面与 capture 的并集，扫描范围使用 tight bounds。结果 mask 将原点重置为零，保留现有载体尺寸与 vector flags，并丢弃旧 indication cache。

普通光栅 helper 在同 DPI 和原生 2x/4x/8x 路径保留 raw 位深分派及原生白色补量缓存算术。来源块存在时，按裁剪后的目标网格物化所覆盖的每个目标块，随后才根据 density、alpha 和位深决定是否跳过像素写入。因此缩小后的末尾不完整采样格也能保留透明 helper 块。普通来源缺块保持 absent；同 DPI 不透明 owner 使用原生白色填充。普通 renderer 的 2、16 位分支保留原生像素跳过。RGB24 使用原生相邻 byte 读取，超出物理 backing 的访问会被拒绝。

PaintMono helper 按 owner 的整数原点复制各 child 的 raw 像素，独立于 child DPI、来源可见性和 density。精确整尺寸 CopyAll 保留稀疏拓扑。普通 Copy32 保留部分缺块、对齐完整缺块的延迟释放，以及对齐行和未对齐像素分支的末尾游标访问。跨位深复制使用原生 typed Get32 转换，包括零 alpha 下的隐藏 RGB。即使只有一个 helper 含选中像素，两平面也都参与扫描。

## 像素、边界与物理块

| 浮动 kind | helper 像素选中条件 |
| --- | --- |
| General 1 或 targeted PaintMono 3 | 主 helper 的 byte alpha 非零 |
| PaintMono 2 | 任一 helper 的 byte alpha 非零且 RGB 不为白色 |

测试使用独立打包字节见证。依次为零 alpha、不透明白、alpha 1 的黑色和 alpha 128 的红色时，General 选择后三个，PaintMono 选择后两个。64 位 alpha word `0x00ff` 转为 byte 零，`0x0100` 转为一。白色判断使用生成的 helper 字节。

扫描器访问 tight bounds 内存在 backing 的 helper 块。任一 helper 块存在且 piece 起点有效时，先物化对应 mask 块，再测试像素。选中像素裁剪到载体逻辑尺寸；部分逻辑边缘外的物理 tail bits 被忽略，但有效块仍保留。piece 起点在载体外时跳过整块。扫描器不执行块优化。

非空 mask 发布 Mask 状态 3，bounds 为完整载体中选中位的 extent，并保留访问过的空块。空结果发布 Cleared 状态、丢弃新 mask，且不创建新的浮动 continuation。内容选区改变选区 bounds，保留所存储的完整浮动图像。

## 历史和失败

Document adapter 先结算已有浮动图像，再准备新导入。每次准入的粘贴均记录选区历史，包括空结果和 cleared-to-cleared 变化。非空导入增加新浮动历史项，并调用一次可选 preview validator；空导入省略该历史项和回调。已有浮动结算与本次导入组成一步 Undo/Redo。

活动浮动图像在结算之前也参与 `Document::modified()`。仅选区变化的空导入保留普通画稿和 clean 状态；其独立选区发布可按[矢量指示合同](vector-indication-contract.zh.md)更新原版矢量指示字段。Undo 恢复原选区载体、payload 和画稿，Redo 恢复已准备的不可变结果。

payload 校验、helper 构建、mask 分配和分组历史在私有候选中完成。无效数据、不支持的 consumer 输出、资源失败或 validator 抛出异常时，候选不发布。重入 Document 修改使旧候选失效，保留较新状态及其既有 Redo 分支。

## 限制与证据

转换结果、临时图像、预览和辅助图块共同核算存储和工作量。便携转换检查输出缓冲区的可表示范围，原生辅助绘制按实际存在的块核算。遮罩遵循[选区载体规则](selection-carrier-contract.zh.md)。尺寸无效、运算溢出或访问越界时停止发布。

非整数或其他非原生 DPI 比例使用既有便携光栅 adapter。矢量内容使用既有认证 vector-helper consumer 及其资源准入。重新生成的矢量缓存物理分配、便携 DPI adapter，与原生光栅 helper 分配等价性分别界定。本接口提供 headless C++ 执行；剪贴板偏好与菜单属于独立集成。CEL、DGA 和 PFF 保留布局；C++ 使用方需按新增 API 重新构建。

静态依据为 PaintMan 6.6.0：`sub_61CE10`（PaintMan Win32）组织导入与历史，`sub_61BF80`（第 `892795` 行）扫描 helper 块，`sub_61BAE0` 准备普通 helper。`sub_63C4A0` 在光栅分派前分配，对应缩小路径为 `sub_63CD80`、`sub_63D1E0`、`sub_63D5D0`。PaintMono 复制依据 rcwCmn Win32，跨位深 CommonCopy 为第 `211231` 行，白色透明判定为第 `29712` 行。

专项测试覆盖七位深 literal bytes、稀疏 helper/mask 块、one-past 游标、逻辑载体边缘、owner 原点、kind 3、既有矢量 helper、32/64 位接收文档、历史、已有浮动结算、分配失败和重入拒绝。

```sh
cmake --build build/macos-arm64 --target PaintMan paintman_paste_content_contracts paintman_clipboard_contracts paintman_preview_contracts paintman_document_history_contracts paintman_selection_target_contracts paintman_floating_contracts -j 4
ctest --test-dir build/macos-arm64 --output-on-failure -R '^paintman_(paste_content|clipboard|preview|document_history|selection_target|floating)_contracts$'
```

验证由原版静态分析和本地核心执行组成。未执行原版 runtime 像素对照、Windows、鼠标控制和真实数位笔验证。


生产菜单、常驻剪贴板偏好与 ConvertPaste 接线见[选择与剪贴板工作流](selection-clipboard-workflow-contract.zh.md)。
