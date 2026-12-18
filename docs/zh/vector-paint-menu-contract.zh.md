# 矢量 Paint 菜单合同：Vert Clear 历史字段归属

本页翻译[英文合同 §4.7](../vector-paint-menu-contract.md#47-vert-line-route)的 typed receiver ownership 条款；其他菜单分支以英文全文为准。

Line、Vert-Line 和全部子平面均为 Vert 的 Temp 使用与混合 Temp 相同的显式 Vert 收集器。FullPlane 通过 `44D560 -> 646550` 捕获每个被选 child 的 LC 列表及其几何依赖。没有 LC 引用的孤立 Vertex 或 Model 不进入该快照，Undo 后仍保持已删除。非 FullPlane 捕获使用已准入的 LC 窗口。

回放保留接收方 Common 字段和已有槽的后缀；新激活槽的后缀为空。LC 使用接收 child 的当前颜色。全部分配器 H 槽按有序释放和固定 ID 激活演化。存活的 child 拓扑排在前面，恢复的依赖按发现顺序追加。这些字段独立于首次 Clear 结果以及 canonical save 中仅在 Load 执行的变换进行验证。

## 空间粗测未命中的命令尾部

对应[英文 §4.3](../vector-paint-menu-contract.md#43-spatial-selection)：worker 粗测未命中后，Document 命令仍执行指示状态刷新尾部（`66F88F -> 615390`）。它保留选区和双向历史，并发布一次 runtime generation。没有活动指示、也没有新的谓词命中时，完整文档载荷保持不变。直接调用 `apply_vector_clear_menu` 不执行 Document 尾部。参见[指示合同](vector-indication-contract.zh.md)与[选区流程](../selection-clipboard-workflow-contract.md)。
