# 颜色选区命令合同

```cpp
bool Document::can_select_color(SelectionColorCommand) const noexcept;
bool Document::select_color(SelectionColorCommand, Pixel reference,
    const std::string& label, bool additive_space = false,
    bool minimum_width = false, std::stop_token stop = {});
```

统一headless命令将Color、ColorAdd、NotColor、ColorSpace分派到既有[光栅](../raster-color-selection-contract.md)、[矢量位图](../vector-color-bitmap-selection-contract.md)及[对象标记](../vector-color-primitive-selection-contract.md)producer，以一个selection/floating Undo step发布selection、画稿indication字段和global。UI接线与结算见工作流合同；原版运行验证独立。

入口query要求current owner/plane visible，排除owner family bit40000000，仅ColorSpace排plane mode4。不检查selected、busy、runtime operable或plane high nibble。Current索引无效或command值非法时返回false无历史；进入raster/vector分支后，保留各producer既有decoded证书，非法或不支持输入在发布前抛异常。

先快照旧selection，再结算准入floating，之后重新解析current owner/plane。执行侧只重复visible门，不重复auxiliary或Space-mode4 query。私有producer切点保留此区别，既有public分支函数的query行为不变。Visible但high nibble未处理、结算后target不可见、raster Space低于32均为history-only。Bool表示已准入/记录，含这些情况及primitive零命中；原版primitive的beep/return不作为发布失败。

Reference Color64、ColorSpace Add修饰及bitmap minimum-width均为显式捕获参数，Space忽略reference。Vector按application VecselectType bit0分支，无application绑定时fallback到runtime selection flags；其他位不改变直接颜色比较。Minimum-width只供bitmap几何消费，沿既有Float32 raw下限9.600000381469727（4119999A）。

## 首次执行效果

| 分支/结果 | 效果 |
| --- | --- |
| Raster无有效extent，Replace | 只clear selection及gated旧indications/global。 |
| Raster无有效extent，Add | Preserve selection、marks、global。 |
| Apply request与page-in-carrier无交集 | Replace clear，Add preserve。 |
| 非空Add且旧FullPlane | Preserve，即使已建scratch。 |
| 非空Replace或Add旧Cleared | 写bitmap后刷新native indications。 |
| 非空Add旧Rectangle/Mask/VectorIndicated | Union后刷新，state4沿既有worker归一；像素相等仍刷新。 |
| Vector bitmap Replace | 扫描前clear，再按bitmap效果处理。 |
| Vector bitmap Add无hit/extent | Preserve。 |
| Vector primitive | 直接发布marks、plane/owner summary、selection、global，无geometry刷新尾。 |
| History-only | 保留结算后的selection/indications。 |

效果为显式worker结果，不由selection相等推断。Clear使用native gated worker，旧global=false可保留orphan marks；Preserve不执行marker或geometry pass。

Primitive Color/NotColor清selection，Add及additive Space保留。Alpha0 LC的MC flags20/400、member selector0/7、空SC及无效width/bounds仍可得到10020/10400，不要求光栅几何；没有Region的匹配Face也可标记。Add miss可保留旧MC mark，同时将current plane/owner summary改0且global active，三者独立。

## 历史与浮动所有权

组顺序为旧Select、可选materialization/Size/topology内容、Floating(mode1)。首次primitive marks不进入color-content历史快照。Unpaired Select恢复selection并按当前application偏好重算indication；对于始终留在graph中的既有target，旧selection为Cleared时首次Color可mark/global=true，而Undo/Redo均清marks/global；Select replay不重跑颜色predicate。AddLayer独立保留detached对象，新增foreign vector层可在Redo以其保存的primitive marks重插而global=false，沿既有对象identity历史合同。

Foreign结算沿既有AddLayer/topology，之后读新current。Space可从mode1入口准入，结算使foreign mode4 raster成为current后仍执行；下一次对新mode4 target做入口query则拒绝。

本地与targeted结算按唯一runtime owner/plane identity绑定；raster保存实际目标与受影响geometry，vector使用typed Draw/Paint或限定extension storage历史。常驻导入的选择命令也使用原生来源解析，见[工作流合同](selection-clipboard-workflow-contract.zh.md)。

Raster结算按物理transfer区域保存历史；Size/origin或child WH改变时另拥有受影响geometry与raster child。scope外sibling、其他owner、root metadata和无关marks保持live。普通finalizer复用相同scoped发布，不追加统一尾刷。

Raster历史沿实际物理transfer区域保存；不承诺与原版分配字节完全一致。持久格式不变，C++消费者需按更新header重编。

## 发布、边界与依据

Source witness、floating、history、producer结果和runtime均私有准备。共享guard在准备后复核document/selection/floating generation、source layout/bytes、mutable-mask generation、application flags/global、attached临时层、grid/guide/path及history currency，最终stop后不抛异常发布。非法输入、资源失败、取消或重入替换保留live文档、较新状态及已有Redo。

源快照、清除和刷新步骤核算各自的存储和工作量，各raster/vector producer保留自身storage/work边界，不声称全部成本合并成新全局账本。Scope绑定/回放计入ID访问和offscreen存储；owner/plane ID重复或丢失在发布/回放前拒绝。Document及borrowed storage须串行访问。

权威为PaintMan6.6.0，完整锚点见[英文合同](../selection-color-command-contract.md#publication-limits-and-evidence)。Mode dispatch文档401–459为public/local wrappers；PaintMan1043092为674D60 query，1043661为6752B0组，1047603/1047696为结算后target/visible，1047737为低32 Space；1046557–1046589为vector前清/分支，1047392–1047469为direct summaries/global，1045553/1046267为raster extent，884239–884272为apply/FullPlane Add，883125/883444为bitmap刷新；119537/120395/120429/882849为Select，127427/127461为Multi顺序；895044–895096/895292/895350为Float1 metadata，895584–895638/895759为先typed内容后Float，953132–953159/953237/123543/124075为target RasterPlane offscreen历史。

MacOS arm64新命令79 checks、共享图层转选区1090 checks通过。直接覆盖四命令、无有效geometry的Line/Face发布、偏好分支/minimum width、Preserve/ClearOnly/Refresh、未知nibble/低32 history-only、结算后mode4、foreign current重解析、既有对象及foreign AddLayer回放、本地raster标记隔离、targeted sibling保留、mixed-DPI Size、mapped/unmapped/replay重复ID、128平面取消、分配失败及最终slot的stop/selection/preference变化。17项focused首次16通过、1个既有正向vector-color fixture未满足其先前floating capture准入而失败（总210.38秒）。该fixture现显式启用runtime operability并绑定carrier DPI144，沿capture/history要求，不改原断言。修正后vector-color522 checks通过，failed-only CTest复测1/1通过（0.09秒）。这表示修正后全部17个所选target通过，不是一次17项完整绿灯重跑；命令见英文合同。[图层桥接验证](layer-selection-bridge-contract.zh.md#静态依据与验证)中既有无关Paint fixture失败不在此次focused集合中。未执行原版runtime、Windows、UI widget、真笔、鼠标控制或打印机验证。
