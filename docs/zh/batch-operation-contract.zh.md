# Batch 操作合同

英文权威：[Batch operation contract](../batch-operation-contract.md)。

无界面引擎实现 PaintMan6.6.0.0 的32个具体 factory ID，即1..35排除12/13/14。Input1、Output2、ConsecutiveFill23沿用专用模型，其余29种由 `BatchOperationItem` 表达。[BatchSet合同](../batch-set-contract.md)定义调度、保存门和回调；本合同在既有 raster/vector 消费者准入范围内定义 item 行为。

## 参数与分派

41条 common 记录包括选择、focus、ShowDialog、OwnSetting、18组 family Select/Check 及 MakeAdjust。family 精确匹配原版表，且两项规则均非零才命中。Item 选择不依赖目标的 current/marked 状态。Raw archive保留未知 factory；选中执行时拒绝。Native host在实际未知对象存在时拒绝载入。

| ID | 操作 | 参数及行为 |
| --- | --- | --- |
| 3–6 | Contrast、AutoContrast、ToneCurve、Level | Tone保留4个count和全部128个8字节POINT，只执行活动点；Level保留4通道整数level和binary64 gamma。 |
| 7–11 | Soft/Hard Blur、Soft/Hard Sharp、Invert | 无subtype参数。Invert对非零alpha取反RGB，mode4只取反alpha；二值Paint的白色/零alpha变不透明黑；不支持的低深度leaf保留原版identity。 |
| 15–18 | Unsharp、Gaussian、HSV、ColorBalance | 精确整数/binary64字段和global映射；Gaussian按runtime选择毫米或像素。 |
| 19–21 | LineVolume、LineSmooth、Dust | LineVolume用whole/direct宽度流程，忽略mark但保留child可见及非busy要求；两种Vert21210001/21220001均执行，Paint子类在宽度分支跳过。Smooth用未绑定scope处理可见Vert，正raw damage记录full VecDraw；Dust沿既有滤镜合同。 |
| 22–25 | ColorReplace、ConsecutiveFill、受限AirBrush、Split/Send | 有序颜色列及原版Done；BFIL见[专用合同](../consecutive-fill-contract.md)。 |
| 26–27 | ChangeSize、ChangeResolution | size-unit0用当前DPI及View宽高；物理单位用Cel宽高/分辨率换算。Resolution不重采样，显式View像素与dialog值分别保存；wire拼写为ViewResolutiont。 |
| 28–31 | MirrorH、MirrorV、RotateLeft、RotateRight | 忽略mark/visibility变换全部准入root及child。 |
| 32、34 | ConvertLayerToPaint、ConvertLayerToRasterNormal | 绕过menu选择query；DGA mode2跳过；LeaveSrc控制保留源，使用typed stack history。 |
| 33 | ChangeBlankSize | 等extent只改margin；改变extent则resize、平移origin并清history。Native-object writer量化RCLength，raw writer保留wire值。 |
| 35 | LayerVisibility | 对命中owner赋raw signed值，即使原值相等；只标visibility dirty，不建history。 |

PFF取首个匹配label；首条错宽阻止后续duplicate生效。整数4字节、浮点8字节、颜色64bit；Motion的ShowScore另为2字节。载入/保存不钳制inactive或无效原始数值，执行在发布前校验实际消费值。ColorReplace只为新建且不足7的行补默认值；显式AirBrush/Split不补行。缺失的unsafe AirBrush ListSize/ColorNum、geometry extent或4项Blank值明确拒绝，不重现原版未初始化局部变量。

OwnSetting0在载入/准备3/5/6/15/16/17/18/21时一次性解析Filter全局设置。Raw档案须显式提供 `operation_globals`；native host读取对应owner。解析不改写ExactRaw叶。ShowDialog由显式accepted-settings provider替代：Cancel返回2，接受包只替换私有item，不提供dialog UI。

## 历史与发布

滤镜绕过普通selected owner/plane选择器，保留child visibility、mode4、region-selection和raster前缀行为。具体滤镜即使外层history0也建立逐owner raster history。MakeAdjust向最后Adjust owner追加或以末owner的尺寸/depth/DPI新建，选择新增child并记录AddPlane/AddLayer，但返回1；发生修改不意味着最终状态1219。

LineVolume、Smooth保留内部历史。Vert主线生成子层VecDraw ROI；Paint/Shape中Pure-Line的raw damage合并为VecPaint。每个owner一次发布compound revision。Draw ROI扩张16个raw单位，以完全包含LC bounds选择；Paint ROI按重叠LC bounds浅复制LC。Raster companion历史仅覆盖各child实际正半径worker矩形；重放保留live Common、无关child列表，并使用live Vert颜色。Full VecDraw复制6个base pool，Paint为12、Shape为13，只清ordinary Vert topology。原生leaf复制规范pointer sentinel及flags；cached manager与当前receiver在切换owner后仍是不同对象。Draw/Paint历史模式切换经内部cache桥接保留active/retired pool、allocator及Border，不经过持久codec；replay更新配对cache，其他owner的cache原样保留。

ColorReplace、AirBrush、Split遵守外层history标记，只保存typed raster/Paint内容，不囊括无关companion。无命中column在history1时返回2、history0返回1219。Visibility不建Undo；Resolution及改变extent的Blank清历史。页面变换记录逆几何及选区状态，后续无历史visibility不会被content Undo回滚。

滤镜费用跨owner累计；后续资源拒绝保留已提交owner及内部历史。Column共用一次操作账本，完整成功才发布私有候选；取消或unsafe profile不发布当前部分候选。

## 受限颜色列

AirBrush逐行执行。每行先将mode5白色规范为零alpha再去重class，随后冻结输入。均值只包含列出的class，未列出的中心及邻居不参与。32bit匹配key与原始WORD均值不同；RGB按非零alpha计权，全透明邻域保留白RGB。低深度虚拟Get32/Set64、物理块保留及写入顺序沿原版。

Vector AirBrush按当前plane的solid Face颜色或未着色Region的透明白分类Border Regions；与另一请求class相邻的选中Region也可新建Face。raw16 bbox除16、外扩1并裁到page得到pixel bounds。受限均值及两次冻结膨胀后，每行/plane创建一个共享embedded texture，flags0x12、raw scale16；更新Face/material反向引用并保留Region拓扑。

Split保留所选LC/material class并通过既有worker退役拒绝成员。Raster Mask要求owner/child的32或64深度相符。Send即使在64bit backing也按原版4字节步进，用source物理行stride复制4字节并将源写00FFFFFF；完整64bit PFF比较和最后destination类别选择独立于raw copy。Batch不Optimize清空块，后续canonical保存可以执行Optimize。

## 页面变换

Raster kernel覆盖7种深度，按tile-Y/tile-X遍历已分配块，只排列逻辑像素而不优化survivor padding；2bit sample1沿原版Get/Set降为0。混合奇偶origin用signed截断。Frame点、Text外origin、vector点/控制点、保存bounds、width/material、Border及Ruler/Shape扩展各走typed handler。旋转交换page宽高，镜像不交换；负轴变换按需交换MC两侧及loop selector。未消费material suffix及无关Common在逆向重放中保留live值。

未知/opaque root及unsafe图引用原子拒绝。Geometry与render准入独立，本项不关闭Text/font、SVD、独立vector编辑/渲染和原版runtime台账。

## 依据与验证

保存的PaintMan6.6.0.0 x86 ASM中factory6AC140为1131807–1132558，driver6BA9A0为1155262–1156229；LineVolume child分支、Vert ROI和compound发布5866C0为638948–639305；full VecDraw44D850/44DEC0为125720–126754；Shape leaf5A8AF0为698054–698158。

batch_operation、page_geometry、batch_driver专项检查字面PFF、真实worker修改、选择性Undo/Redo、限额及失败发布；batch_workflow_cli及既有BatchSet专项执行实际生产CLI。本轮只用原版静态依据及重建macOS CPU执行，未运行原版、UI/UX、真笔、鼠标控制或Windows验证。
