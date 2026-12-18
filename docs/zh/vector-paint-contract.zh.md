# 矢量 Paint 归档与渲染合同：owner 与 child 准入

本页翻译[英文合同](../vector-paint-contract.md)中普通 owner 渲染器的元数据准入段落；其他归档、数学和资源条款以英文全文为准。

owner 渲染器接收已经准入的上下文：相同 DPI、基础比例 16、过采样 2，以及 32 或 64 位输出。普通缓存文档适配器要求 owner 为 mode 1 或 4 且浓度为 100。Paint child 接受 mode 1 至 5、浓度 0 至 100；渲染颜色由保存的材料决定，与这些 child 设置无关。owner family 必须是 `0x21200000` 或 `0x20800000`，owner DPI 与文档相同，深度为 32/64，且通过零 `Length` 位置检查。

渲染前验证全部 sibling，包括隐藏平面。支持的 Face alias 不得带 raster，位置必须为零。平面可使用与 owner 相同的尺寸、深度和分辨率，或原生 16 倍载体：深度为零、分辨率为 `binary64(DPI * 16)`，宽高均为零（构造状态），或恰为 owner 宽高的 16 倍（Document 几何操作后的状态）。两种载体均允许非空 Face。完成验证后才按可见性排除输出。

mode 4 的 Paint `0x22100001` 与 mode 1 一样渲染既有材料：原版 `62FC10 -> 646E20 -> 5987E0` 使用保存的 solid、Gradation 和 Texture 颜色。`66FD10` 的灰度投影只作用于新 Fill 输入，见[矢量 Paint 菜单合同](../vector-paint-menu-contract.md#32-color-projection-and-the-face-write)。`has_unrendered_content`、完整 composite 和 `composite_pixel` 共用已准备的 owner。Paint 两个 alias `0x22100001`、`0x22100002` 都遵循这条材料规则。

owner mode 2、3、5，或浓度不是 100 时，进入完整[原生图像输出](../native-image-output-contract.md)路径；`has_unrendered_content()` 独立验证该路径，不以 Fill 编辑准入作判据。Line sibling 的普通缓存证书仍要求浓度 100、mode 1。owner mode 4 使用与 mode 1 相同的普通 RGBA 终端（`63C4A0`）：文档图像输出继续绘制下层，主 Preview 在绘制它后停止。对应栈和缓存构造边界见英文菜单合同的普通图像与主显示消费章节。
