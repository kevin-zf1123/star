# 图层转选区合同

```cpp
bool Document::layer_to_selection(const std::string& label,
                                  std::stop_token stop = {});
```

核心命令实现SELECT_LAYER_TO_SELECT（public40323/local0x1906）的有界bitmap路线。当前root缺失或family不是10008000时返回false且不登记历史；family匹配但载体非法或超出decoded源证书时，发布前抛异常。结算floating前绑定源owner runtime identity，结算后读取同一owner的child0位图，不解析current plane。Owner/child的selected、visible、locked、operable、density、opacity mode、颜色及childXY不参与该路线。

源证书为单个普通10000001 depth1 raster child0，actual DPI有限正、child/offscreen WH/depth/DPI一致、8192-byte MSB-first块合法且physical edge padding为0。Owner depth1；owner DPI可与source offscreen/live selection不同，不重采样。其他actual depth、specialty offscreen、任意header脱节和非零physical tails在证书外。RegionSelection表示owner/child/offscreen WH/DPI一致的canonical live carrier。

这是headless C++ consumer。CEL/DGA不保存RegionSelection，因此不新增看似转换CEL却丢失结果的CLI。反向持久化导出见[选区转图层合同](selection-layer-bridge-contract.zh.md)，UI命令与ConvertPaste独立。

## 清理与载体定位

先清除旧carrier backing、state、bounds、indication cache及origin，保留live WH及actual DPI。之后用source owner rawXY和旧live尺寸定位，不用source bitmap尺寸。

Page为[0,0,PW,PH]，旧live尺寸(W,H)，source origin为O。求I=([O,O+(W,H)]∩page)，无交时I为原点空矩形。I等于整page时不增长；否则正gap加1，左/上向上补齐256，右/下保留该整数距离。新WH=(W+padL+gapR,H+padT+gapB)，newOrigin=O-(padL,padT)。

8² page/live的独立控制：

| source rawXY | 新carrier | 新origin | 空source的bounds |
| --- | --- | --- | --- |
| (4,-2) | 264×11 | (-252,-2) | (256,0,0,0) |
| (-4,0) | 13×8 | (-4,0) | (0,0,0,0) |
| (20,20) | 17×17 | (20,20) | (0,0,0,0) |
| (0,0) | 8×8 | (0,0) | (0,0,0,0) |

沿原版坐标规则，不改成直观source-owner平移。首行若source bit为(2,1)，结果仍在carrier(2,1)，对应document(-250,-1)。

## Extent与物理Copy1

扫描source logical非零位的tight extent E，不修改或Optimize源backing。Present-zero块不产生extent。非空E在source/destination使用相同原始left/top，只按双方physical carrier裁写；不pageclip、不加扩容padding。始终发布state3、bounds=原E，即使所有目标写入被裁掉。8² live配1024×8 source且仅bit(900,0)，输出仍8²全missing、state3、bounds(900,0,1,1)。

Copy1保留这些物理所有权规则：

- 精确覆盖source/destination完整WH时走CopyAll，保留absent/present-zero/present-live。
- Missing完整aligned256² fragment不分配，partial missing分配zero块。
- Present source fragment无论零与否都物化目标块。
- Partial-width最后一行后仍推进cursor，内部256边界可能额外物化下一zero块；full-width raw-row无此推进。
- E外present-zero不复制，输出不Optimize。

Page/live/source均768×512且bits为(1,0)、(513,255)时，E=[1,0,514,256]。Middle tile(1,0)缺失时，output presence={(0,0),(0,1),(2,0),(2,1)}；若middle present-zero，仅再增加(1,0)。E外source tile(1,1)不复制，两个terminal块全零；结果mask的logical bits/presence独立拥有。

Source无selected bit时，保留上节定位后的clear header，仍登记历史；不发布state3或mask，源present-zero backing不改。

## 历史、发布与边界

每次准入含空结果都登记一个Undo step。无floating时仅改selection history，保留普通dirty及画稿；有floating时先结算，再读绑定源，同一Undo恢复旧selection/floating及结算画稿，Redo恢复准备结果。不插入层、不导入style。

沿既有unpaired selection history：saved state4恢复为state3，重建indication cache，同尺寸恢复保留live carrier DPI。Saved state0不快照origin/bounds，因此空源首次可能保留非零clear origin，Redo则origin0/empty bounds并保留当时live WH/DPI；不引入exact paired snapshot。

重建在私有candidate准备source witness、bitmap、floating settlement、indication刷新及history。准备后复核stop、document/selection/floating currency、source identity/layout/bytes、borrowed-mask mutation generation、application indication state、共享temporary layers、grid/guide/path及history currency，再以不抛异常swap发布。分配失败、非法数据、取消或stale源不发布，保留较新状态及已有Redo。此为现代原子策略；原版先enqueue历史再做bitmap，未见等价cancel/rollback保证。Document/backing须按[图层工作流所有权合同](layer-plane-workflow-contract.zh.md)串行访问。

源遮罩和活动遮罩的尺寸须能转换为原始坐标，且存储大小可表示。位图操作累计核算保留的源副本、密集遮罩和物理图块访问；共享floating/history/indication helper保留各自既有限制。坐标溢出、非法tile map、不支持header、过大扩容或资源总量拒绝。仅新增C++ symbol，public数据layout和CEL/DGA schema不改。

## 静态依据与验证

权威为PaintMan6.6.0静态ASM，完整地址见[英文合同](../layer-selection-bridge-contract.md#static-source-and-validation)。PaintMan149825/174042/1044383–1044519为query/router/6759C0；1043661为selection/floating history prelude；881653/882512/882578/95120为定位、clear、commit、rawXY；899730/899985/947624为growth/AllocateRect传播；119537/120395/882849为selection snapshot/replay。RcwCmn166796为logical GetExtentRect，215671–216661为Copy1，215819为full shortcut，216076/216105为missing分支，216278/216464为partial-width terminal cursor，223907为AllocateRect。

[图层转选区测试](../../tests/layer_selection_bridge_contracts.cpp)覆盖定位、混合 DPI、稀疏块和空块、浮动内容结算、源或选区变化、分配失败与撤销。选区图层中多个坐标可以引用同一物理块。即使编辑器改变底层存储的所有权，导入后各坐标的源字节也应保持不变。

生产菜单、常驻剪贴板偏好与 ConvertPaste 接线见[选择与剪贴板工作流](selection-clipboard-workflow-contract.zh.md)。
