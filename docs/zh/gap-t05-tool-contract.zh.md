# GAP-T05 工具开发与验收合同

本文件是[英文权威合同](../gap-t05-tool-contract.md)的读者译本，记录当前有界工具实现。CEL/DGA/PFF格式不变；公开C++布局与签名已变化，
包括Document、Layer、Plane、FillResult、RasterStrokeSession、NativeViewport和Spuit
取色API，调用方需要重新编译。

下述有界目标族包含活动Dust的ROI history，以及backing-only和dirty-only结果发布。原版Windows鼠标观察覆盖所列视图转换。实体笔与驱动需要单独实测。本合同不关闭GAP-P04、GAP-V01的
其他矢量手势适配器或全项目像素、平台、发布一致性。

## 原生证据与实现对应

| 范围 | 原生依据 | 实现与直接测试 |
|---|---|---|
| Bucket / Close / Spread | Bucket与Close Fill family、Close Fill solver、Spread Fill合同 | fill.cpp、consecutive_fill.cpp普通/范围适配器；fill、consecutive_fill、vector_fill_boundary、fill_options_ui、canvas |
| Blur / Dust | Filter lifecycle；579E40、57A670、658650、6614D0 | filter_tools.cpp、filter_dust.cpp、raster_history.hpp、document.cpp、selection_raster.hpp；filter_tool、filter_dust_tool、filter_dust_history、filter_tool_ui |
| Joint / Volume / Color | Raster JointLine、JointLine与Volume tool合同；5830F0 / 582FE0 | joint_line.cpp、line_volume.cpp、line_color.cpp；对应core与UI测试 |
| Spuit | Spuit backend | spuit.cpp、Canvas取色；spuit、spuit_ui |
| 图层移动 | LYMV session/history；630270、bootstrap43AD80、bind541250/546520、factory62C460 | layer_move.cpp、vector_document_geometry.cpp、Document runtime history、Canvas producer/session；layer_move、layer_move_gesture |
| Zoom / Hand | Zoom/Hand viewport合同、view constructor45E120 | viewport.cpp、Canvas与selection orientation；viewport、canvas、layer_move_gesture、guide_ui、swap_ui |

原生英文资料的完整链接见英文合同同名表格。本任务通过live IDA检查匹配的
PaintMan win32 IDB，并交叉检查导出ASM。只读审核分别检查fill/Spuit、低位深滤镜与
mixed-DPI线修正、高DPI JINT、attached移动与视图所有权；本范围无未处理的blocker
或required。静态证据、功能测试和原版运行观察分别记录。

Vector fill owner与raster JINT保留既有owner DPI等于document的准入。
其mixed-DPI补齐指child target/offscreen密度，不代表任意owner/document网格。
未知或opaque目标族，以及超出public header有界几何的输入继续拒绝。

## 填充worker与provider路由

Raster BKT、CLFL、SPFL准入canonical 1/2/8/16/24/32/64位。共享native offscreen
转换保留逐深度getter/writer：1位coverage、2位透明/白/黑编码、8位coverage、16位
alpha/gray、24位BGR及32/64位颜色。灰度取RGB高字节并计算`(2R+4G+B)/7`；2位转换
使用alpha128与gray127阈值。8位Bucket写inverse red，不依赖输入alpha。2/16/24位
Bucket和Close Fill的原生无写入分支继续无写入；separated仍可materialize存储。
执行、存储变化与changed pixel count分开，合法performed或storage-only操作可以记
history，不制造像素写入。

Vector BKT/CLFL/SPFL消费Paint212或Select208 Paint plane及native raw16 geometry，
不用raster近似。它们保留原始Face flags、材质身份、backlinks和无关archive字节，
不按owner storage depth拒绝合法vector packet。现代有界profile在发布前拒绝无效
ownership、不支持的材质或资源超限。

普通BKT把`ownerSeed*16`向零截断为原生整数POINT，保留同一owner像素内的subpixel
差别。它读取实际RegionSelection：state4使用已保存Select208 cache，同时以独立
bitmap检查seed；FullPlane准备physical carrier矩形。非空转换candidate list若
查询失败，不回退到整个Border；空candidate list保留全Border查询。selection
materialization、gap repair、直接Face写入、IncludeFill Line处理和pending Region
materialization按原生顺序执行。separated vector Bucket跳过普通gap与Include分支。
同色执行仍可performed，独立于物理变化。

Vector CLFL要求整个Region在prepared mask内；矩形scope保留独立原生分支。
OnlyTransparent写入前检查Region Face数，不把透明Face当成缺少Face。
IncludeFill/WholeVector Line处理和末尾pending materialization保留。SPFL在press
捕获第一个raw Face命中，白色或alpha0仍有效；只填空Region，要求完整mask containment。
Effect1/2/3分别用32/80/128 raw阈值，否则16；正width或height任一低于阈值即可。
复制gradation/texture Face共享原材质并追加互逆backlink。Canvas冻结样本，支持
取消、延迟发布、Undo/Redo与CEL重开。

Bucket公共broker现在处理其原生option命令，不再经通用shortcut固定修改Gap px。
2521–2524不支持命令保持禁用，不添加虚构size命令。CLFL/SPFL保留独立typed路由与
当前单位宽度行为。

## 滤镜与光栅线修正

所有worker验证owner/plane/offscreen DPI有限正且metadata canonical；先准备全部
目标再发布compound结果，保留Plane身份。physical mask bits及carrier offset与
logical bounds分开读取。

Blur访问当前与marked可见raster siblings。原版query拒绝1/2位active target；
8/16/24位保留performed无像素变化sink；32/64位使用恢复的Gaussian lane、白halo和
两遍整数算法。px radius与numeric owner ROI不做DPI缩放；metric radius用各target
DPI。dirty保留owner work rectangle；最终mask不截掉选区外source sampling。

Dust按存储顺序执行marked visible canonical raster child；有nonbusy目标准入后，busy child也参与执行。Current mode4阻止准入；unmarked current child不自动参与。[活动Dust合同](../filter-dust-tool-contract.md)定义逐边ROI/单位换算、共享七深扫描线/存储行为、正向physical mask cell与Optimize job域、companion查找/游标保留及正分量damage。Document发布绑定每个消费目标与页面求交后的work ROI，仅正damage记录一个typed item。Undo/Redo复制这些ROI，保留范围外backing及后设选区。Storage-only和dirty-only结果保留两个历史方向，同时置位live plane脏标记；Save清除该标记。Canvas使用此入口，modified通知仅由正damage触发。[普通菜单合同](../filter-dust-contract.md)保留独立目标adapter与配置。

LVOL Add/Sub按target/owner DPI缩放ROI与半径，最后mask映回owner坐标；2/16/24位
保持performed无写入。visible marked nonbusy siblings一起发布；其他worker执行时，
空ROI/zero radius sibling保留native damage anchor。极端矩形及dirty union原子拒绝。
Mult/Div/Const和vector tool UI继续属于独立合同与GAP-V01，按各自目标族边界验收。

LCOL把owner ROI映射到target像素，并在target坐标读取physical mask；低于32位无写回。
与ROI相交的已有backing拥有performed history，透明、mask veto或同色仍如此。32/64
保留原alpha与64位white-key非对称。Tool query检查owner busy与active visibility，
不添加active-plane busy gate；vector query遵循同一规则，见[Vector Line Color Contract](../vector-line-color-contract.md#3-admission)。

Target DPI<=owner的JINT保留低路径未缩放ROI、endpoint谓词、采样色与target dirty。
较高DPI先求source extent与native2-bit contour，再以native32/200采样追踪owner raw16
图，规范化临时Line/Border，关闭ordinary gap并执行raster专用Region integration。
选区和gesture共同gate两端。Metric gap保留binary64直到raw16 lowering；small positive
loop使用严格2*gap拒绝，Region在repair后按live successor迭代。剩余MC0x40 connector
按直接DPI ratio画黑coverage，允许覆盖已有低alpha像素。width、target bbox、inverse
damage和performed分开。所有marked target私有stage，失败/取消不发布。实际Canvas
有compound32/8位high-DPI、取消、selection veto、Undo/Redo和CEL保存重开见证。

## Spuit

Raster七深使用native getter。Paint按raw Face所有权命中，白色和alpha0也可占有；
solid、gradation和合法texture各走原生分支。Null material pointer拒绝，不臆造fallback。

Line/Shape使用已保存LC/MC/SC gates、integer nearest point、Float32参数、有序width
nodes与native endpoint规则。Shape使用exclusive Border及extension owner列表。
VecAntiAlias控制forward/reverse Line ownership，Canvas读取同名偏好。白色/alpha0
raw hit仍遮蔽后续owner。取色不写artwork history。Alt借用支持PNCL、BRSH、ABRS、LINE、
CURV、SHAP、JINT、LCOL、BKT、CLFL、GRAD、SPFL；key release或失去所有权结束借用，
不改变persistent tool。

Canvas 的 mask 平面显示使用 packed RGBA 全零背景。白色 RGB、零 alpha 是另一种背景请求，不能替代透明 mask 结果。

## 图层移动与临时所有权

LYMV支持cached Line、Vert-Line、Paint、Select、Temp、Ruler、Shape，扩展view cache
并平移primitive/material/extension坐标；ordinary child Common与Border metadata
不被整体平移。无cache分支只改root origin。Full Temp20000200普通raster child按
自己的DPI分配，child correction不覆盖root cache correction。

Document在artwork layers/CEL之外持有attached Temp20000200与TempRaster10020000，
使用独立generation。MainWindow新建/打开、replacement view准备、直接Canvas构造只
bootstrap一次：PNCL时vector depth8，否则1；Raster8与隐藏8x DetailLine1固定。
普通raster绑定保留Doc28c几何，只独立扩展Doc290。Sampled Brush导出真实RV和实际
8位coverage，而非composited artwork。release/cancel/destruction清空owned内容，
保留尺寸、origin/depth；stale producer不能清除更新publication。

已支持稀疏8x DetailLine descriptor及移动；空descriptor不能证明PNCL/ERAS实际
DetailLine像素producer。公共tool handoff先结束Brush，再进入LYMV，因此UI移动
persistent empty carrier。Direct Document移动使用真正非空RasterStrokeSession
snapshot验证非空carrier/history，不宣称Brush/LYMV同时拥有输入。

所选current root移动时附带两carrier，mapped primary delta为0仍参与。全部primary
与attached改动先准备后发布。一个LYMV history对换artwork与exact attached pair，
支持Undo/Redo。取消、失去ownership和Canvas析构只在generation仍owned时恢复pair。
非current移动不动pair。Grid/Guide保持overlay-only clean history。

## 量化视图与原版鼠标观察

NativeViewport存4096-unit rotation/flip矩阵、native wrapping signed arithmetic、
包含maximum extra pixel的corner bounds，以及transpose inverse。普通与
ScrollOutOfImage centering规则分别保留。Integral Canvas走native投影；fractional
pan走显式frozen continuous extension。LYMV保存raw integer phase，包括缩小45°
视图。HAND保存初始scroll/raw start，最后使用实时scale/drawable clamp。Point Zoom
recenter并clamp；Rectangle Zoom取integer center。Ctrl临时HAND与偏好控制的Space
HAND保留persistent tool，通知前结束；primary/middle release及重入独立。换图按
replacement自身量化bounds居中。

[原版鼠标观察](../acceptance/gap-t05/native-viewport-mouse.md)来自
Windows 桌面上的原版 PaintMan 6.6.0 CHS，使用 2340 × 1654、144 dpi 的空白画稿。Drawable screen origin(28,181)，down/up保持150ms。
以ScrollBar SB_CTL读取实际视图输出：

| 输入 | Native输入后scroll |
|---|---|
| ZOOM left screen(750,650)，100→200% | (274,111) |
| ZOOM right at200% | (274,111)，不变 |
| Alt+left，200→100% | (0,0) |
| 200%下Ctrl+left临时HAND，delta(200,100) | (74,11) |
| 从该状态显式HAND left，delta(50,30) | (24,0) |

这些数值有直接core回归见证。输入是user32注入，不是实体鼠标/数位板驱动采样。
Remote screenshot只用于定位normal控件；它属于独立remote-Windows workflow，
不是Wine safe-capture protocol。本任务没有旋转视图、native pixel/glyph/cursor/XOR
时序、实体压感或跨窗口driver capture的原版golden。Qt tablet event只证明路由。
未运行Windows/FreeBSD rebuild、package/release或完整CTest。

## 验证与复现

从repo root复现有界构建和测试：

```python
import os, subprocess
names = """fill consecutive_fill vector_fill_boundary filter_tool filter spuit
layer_move viewport line_color line_volume joint_line raster_stroke_session
raster_stroke_pixels vector_boundary_gap vector_boundary_integrate
vector_mask_contour vector_mask_region vector_document_geometry
vector_extension_archive vector_tool_selection vector_tool_selection_binding
document_history native_cel_interop native_storage selection selection_target
operations_mask canvas fill_options_ui spuit_ui layer_move_ui layer_move_gesture
guide_ui joint_line_ui line_volume_ui line_color_ui filter_tool_ui select_rect_ui
selection_ui clipboard_ui swap_ui raster_stroke_ui raster_stroke_provider_ui
raster_stroke_options""".split()
subprocess.run(["cmake", "--build", "build/macos-validation", "--target", "PaintMan"]
               + [f"paintman_{n}_contracts" for n in names] + ["-j", "6"], check=True)
env = dict(os.environ, QT_PLUGIN_PATH="/opt/homebrew/opt/qt/share/qt/plugins")
subprocess.run(["ctest", "--test-dir", "build/macos-validation",
                "--output-on-failure", "-R",
                "^paintman_(" + "|".join(names) + ")_contracts$"], env=env, check=True)
```

导航：[差距审计](../paintman-gap-audit.md)、[工具覆盖](../paintman-tool-coverage.md)、
[功能计划](../paintman-feature-plan.md)。英文合同是实现与验收的权威来源。

Canvas 手势未发布操作时会恢复预览，不发送文档变化通知。
