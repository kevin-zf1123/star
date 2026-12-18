# AutoContrast 文档驱动合同

本文是[英文权威合同](../filter-auto-contrast-document-contract.md)的阅读译本。

## 接口与所有权

```cpp
FilterDriverResult Document::apply_auto_contrast_filter(std::stop_token = {},
    const std::string& label = "Auto contrast");
FilterPreview Document::capture_filter_preview(FilterKind, std::stop_token = {}) const;
FilterDriverResult FilterPreview::run(const FilterSettings&, bool cached_preview = true,
    std::stop_token = {});
FilterDriverResult Document::commit_filter_preview(FilterPreview&,
    std::stop_token = {}, const std::string& label = "Filter");
```

AutoContrast通过[共享capture与typed history协议](../filter-gaussian-document-contract.md)接受 `std::monostate` 参数。Capture持有不可变内容和选区，归属于原Document，别名共享单次接受token。调用方串行访问，在接受前join计算，并保持Document存活。每次run从baseline开始；成功接受消费全部别名。

命令query接受可见owner，family为 `10000100`、`10000400`、`11000800`、`11001000` 或 `18004000`；current child有效且mode不是4，并至少存在一个可见、marked、可操作的child。Owner mark和operability属于执行门。实际raster执行接受其中排除 `10000400` 的四种；命令对剩余family执行handled no-op，便捷raster API则拒绝它。AutoContrast有Apply/repeat，没有Setup命令。Chart和Adjust保留独立消费者。

普通driver在执行前绑定全部child。Marked、可见、可操作的owner按存储顺序处理可见marked child，不逐child检查operability。因此current child是其他mode时，marked mode4 sibling仍可执行；query拒绝current mode4。Plane Common宽高/深度与raster存储匹配；owner Common、child Common、raster及carrier DPI可不同，均保持正且有限。

## 统计与最终应用

Worker保留whole-source baseline，建立三张identity表，再运行[AutoContrast统计与observed-entry算法](../filter-auto-contrast-contract.md)。Common depth64选择65,536项WORD表；其他canonical深度选择256项BYTE表。普通64位AutoContrast映射完整WORD并写回完整结果，包括低byte；它与普通Contrast、Level、ToneCurve的表域不同。

两遍统计均处理完整源，独立于选区、原点、DPI、mode和alpha。第一遍转置遍历；第二遍按普通行序，仅更新逻辑图像中观察到的表项。写锁cursor的组合访问按原版typed clear值物化全部缺失logical tile。低1/2/8位 `GetColor` 将typed标量作为red、green/blue为零；未定义2位code1读为0。Gray16将存储gray BYTE填入全部RGB。低深统计保持私有，因为最终应用对1/2/8/16位raster返回正常false。

统计后，共享表型选区谓词使用：

```text
delta = selection.origin - owner.origin
R = intersect(storedBounds + delta, rasterPage)
q = trunc_toward_zero(pixel * owner.CommonDPI / child.CommonDPI)
```

State0/1忽略stored rectangle，扫描完整页。State2–4在未缩放矩形R为空时返回正常false；否则逐目标像素检查 `q in R`。State3/4还在 `q-delta` 读取原carrier位。Raster和carrier DPI不增加比例。矩形非空但mask全零时仍成功，并保留统计backing。

普通RGBA写入使用完整存储alpha门控；mode4通过red表映射alpha并保留RGB。Mode5不增加white-key门。RGB24使用[第四物理字节](../filter-rgb24-contract.md#physical-layout-and-writes)；选中mode4写入可影响未选邻点或padding。统计已使全部tile存在，因此最终应用不使用缺块RectFill快路。实际准入访问越过最后物理样本时，在解引用前拒绝完整候选。

## 结果与history

正常worker false恢复当前child的精确字节及稀疏拓扑，包括删除临时统计分配。前序成功child和普通prebinding dirty保留；driver停止，不处理后续child。正常Skipped/WorkerFailed保留Redo，不新增history。成功worker即使identity或changed pixels为零也记录原版Applied history。

普通history用child0 Common DPI除以owner Common DPI映射stored selection边缘，裁剪到child0，再为每个绑定child使用该公共窗口；它与最终逆向DPI谓词不同。Cached接受使用各raster child自己的映射窗口，忽略空binding。Cached正常false保持ready，按Applied接受并记录typed history；关闭预览的run保留普通状态/history。回放仅改变绑定窗口，保留native dirty；Save清除dirty。

统计、候选backing、capture及history共同核算存储和工作量。低深或最终矩形为空时，仍先消费完整统计工作量再返回正常false。资源耗尽、畸形存储、坐标溢出、分配失败、取消及过期接受保留完整live文档和history，包括前序私有child。这些原子错误策略属于现代边界，与正常false不同。Raster/DocumentData region adapter保留同DPI目标策略、空矩形提前no-op及完整请求发布合同。

## 证据与检查

静态目标为PaintMan6.6.0.0 x86、rcwCmn6.5.8.0及配套rtwUtl分析。PaintMan 的989916–989987、990059–990071定义query，990469–990472、991171–991184定义Apply/repeat；`65F230` 的1007046–1007120定义精度/备份/统计/最终应用/恢复，`65E740/65ECA0`定义统计；`654220` 的988200–988615定义最终谓词，`61F920` 的899216–899264定义逆向DPI。公共history绑定位于117982–118114。rcwCmn 的26537–28147定义低深getter，171231–171278定义whole-source CopyAll恢复。

`tests/filter_auto_contrast_document_contracts.cpp` 覆盖独立BYTE/WORD字面值、七深统计和正常失败、marked遍历、mixed DPI与原carrier位、identity/storage-only history、sibling mode4、普通/cached回放窗口、私有取消、分配拒绝、过期token及累计限额。既有AutoContrast adapter测试独立保持原接口行为；Contrast、Level、ToneCurve测试消费共享最终谓词。MainWindow将普通direct/repeat接受路由到Document API。原版执行、任意x87状态、其他版本、采样视觉预览、UI/UX、Windows和实体输入不在这些证据范围内。
