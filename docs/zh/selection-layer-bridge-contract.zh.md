# 选区转图层合同

```cpp
bool Document::selection_to_layer(const std::string& label,
                                  std::stop_token stop = {});
```

核心命令实现SELECT_SELECT_TO_LAYER（public40322/local0x1905）的有界canonical carrier路径：追加一个光栅选区层并登记一条AddLayer。源为Document运行时RegionSelection，不解析当前画稿图层/平面；保留选区及浮动payload，不结算浮动。反向图层转选区、ConvertPaste和菜单仍独立。

## 载体与输出

输出family10008000，唯一child10000001。Owner WH、actual DPI和rawXY来自选区carrier，独立于page尺寸/DPI，不按tight bounds裁切或重采样。Canonical owner为depth1/density50/mode1/color0；child为depth1/density100/mode1，fixed color为0xffff00007fff0000，rawXY0且current/selected。两级typed position均为native null Length(0,-1,0)。采用正常bound-host最终投影，新owner current/selected且可见。

名称沿既有重建layer/plane factory标签。原版导出owner使用resource4E50，source child使用4E64；未恢复本地化字符串字节，不声称文字一致。RegionSelection不表示任意外来carrier Common、多个child、Common/offscreen header不一致或非零物理edge padding，这些在证书外。Native schema与public结构layout不改，C++方法为新增能力。

| 运行时状态 | 导出 |
| --- | --- |
| Cleared0 | 返回false，不创建层或历史。 |
| 有mask的FullPlane1/Rectangle2 | 复制实际mask，包括controller bounds外的位。 |
| Mask3/VectorIndicated4 | 必须有实际bitmap backing并复制，不读取或归一vector indication cache。 |
| Lazy FullPlane1 | 必须origin0且bounds恰为当前page；重建fresh page∩carrier。其他lazy full须实际mask。 |
| Lazy Rectangle2 | 重建fresh RectFill(bounds∩carrier)，保留请求controller状态与origin；空覆盖仍建层/历史。 |

物化输入保留present-live、present-zero和absent256²物理块，每输出块独立持有8192-byte MSB-first backing。当前mask只表示logical bits和块presence，fresh padding为0；controller bounds不裁物化源。Lazy fill仅分配非空相交块，无terminal cursor额外块或Optimize。

257² carrier的独立字节控制：

| 请求LTRB | 结果 |
| --- | --- |
| [-2,-1,2,1] | 仅tile(0,0)，byte0=C0。 |
| [255,255,257,256] | tile(0,0) byte8191=01；tile(1,0) byte8160=80；无y1块。 |
| [256,256,257,257] | 仅tile(1,1)，byte0=80，其他字节0。 |
| [8,4,8,5] | 无块，仍新增层与AddLayer。 |

Canonical CEL/DGA保存是独立consumer，既有Optimize删除全零光栅块，同时保留selected bits及存活块padding。导出不Optimize live层；测试区分live CopyAll块所有权与后续canonical保存行为。

## 发布与历史

始终追加root末尾，不使用current+1。原4层/current0时导出index4/current4；Undo删除后current为旧index3，Redo重插并选4。AddLayer不快照旧current或region selection，所以导出后较新selection在Undo/Redo中保留。同一个detached层保留后改名称与backing；既有floating来源仍有效，后续写回仍到原画稿。

输出tile分配前完整认证bitmap、block metadata及访问成本。操作检查载体尺寸、像素数、保留数据、输出、结构元数据和访问次数，计入图块初始化。非法状态、缺必要mask、无效DPI、负bounds尺寸、signed坐标溢出和不可恢复lazy FullPlane在发布前拒绝。

共享AddLayer helper先准备新layer数组、floating remap、attached Paint-manager、label记录及undo容量，再执行最终发布回调。回调复核stop、document/selection generation、page binding及mask mutation generation；之后才以不抛异常move发布单条历史和层。Tile、最终结构及label分配失败/取消保留画稿和两历史分支；较新selection或physical mask变化保留，stale candidate拒绝。准备与使用遵循既有[图层工作流所有权合同](layer-plane-workflow-contract.zh.md)的Document及borrowed backing串行访问要求。

Prepare后单次publish是现代安全扩展。原版先创建/插入层，再执行import/history tail，没有cancel poll或等价原子回滚保证。

## 生产CLI

```sh
paintman_process input.cel output.cel selection-to-layer --selection 255 255 2 1
paintman_process input.cel output.dga selection-to-layer --selection-all
```

Selection为显式运行时请求，不从CEL加载。既有CLI rectangle parser要求正尺寸；完全离开carrier的矩形仍导出空层，core另准入零尺寸active Rectangle。缺失/冲突selection、画稿target参数或非法输出扩展名失败且不替换现有输出。沿既有CEL/DGA切换及原子文件writer，JSON含operation、performed、history_recorded、layers、index。

## 静态依据与验证

权威来源为PaintMan6.6.0静态ASM，完整地址与命令见[英文合同](../selection-layer-bridge-contract.md#static-source-and-validation)。PaintMan149811/174029/1044165–1044375认证query/router/675760；96250/115098/870041/869926/869794认证mode0追加、指针查找与current；899531/951246及881570/915814/868471/898781认证Common/child/offscreen clone与canonical元数据；882623/882685/884428认证FullPlane/Rect/独立indication；120697/120774/78094认证AddLayer dirty及回放。RcwCmn171136为CopyAll，191637–191986为RectFill1Bit，223841为nominal block，143909/149315为zero clear，151946/38712为MSB位序，74109为null Length。

MacOS arm64核心8297 checks、真实CLI46 checks通过。覆盖全部active状态、lazy/full/materialized区别、独立字节/presence/zero padding、bounds外残留位、实际carrier DPI/origin、空输出、indication隔离、append/current/对象history、较新selection、live floating、活动target独立、CEL/DGA、输出前work边界、mask mutation及最终结构发布窗口的stop/分配失败。相关selection、carrier、invert、morphology、indication-history、floating、transform、layer、document-history、native-storage/interoperability及vector-indication/Paint共15项focused suite全部通过（总204.21秒），构建与CTest命令见英文合同；未执行原版runtime、UI widgets、Windows、打印机、真笔或鼠标。
