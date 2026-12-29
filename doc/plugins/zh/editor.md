# 编辑器方法与扩展契约

[English](../editor.md) · [ABI](abi.md) · [制作管理](production.md) · [实施计划](plan.md) · [编辑方法和参数](../../../sdk/editing.zh.md)

## 发给编辑器的请求

方法接收一个对象，原生通道或经过认证的回环连接还可携带字节片段。宿主在访问编辑器结构前先检查整数范围，避免窄化，检查以画稿像素表示的坐标是否有限，并限制字符串长度。首次 `project.get` 之后，面向已打开镜头的方法需要它的 `session`。成功时返回一个对象。用 `system.describe` 协商方法和界面位置。扩展契约规定与插件交换的数据，不授予直接访问原生结构的权限。

| 方法 | 其他参数 | 结果与前置条件 |
| --- | --- | --- |
| `document.get` | 无 | `target,width,height,dga,layers,selection,editable`。需要读取权限。图层包含身份、名称、显示、不透明度、锁、当前平面和各平面描述。 |
| `document.read` | `target,x,y,width,height` | 矩形图块、尺寸和编码。越界或不支持的平面会被拒绝。 |
| `document.edit` | `target,label,operations[]` 和可选数据 | 返回新目标。需要读写权限。成功的一批画张编辑占一次撤销。 |
| `document.stroke` | `target,points,color,width` | 通过 Project 提交一次钢笔手势。每点为 `[x,y,pressure]`，压力在 [0,1] 内。 |
| `document.history` | `target,redo` | 撤销或重做当前画张。没有相应历史时拒绝。 |
| `timeline.get` | `bank,track,first,count` | `revision,timeline,timelines,rate,frames,tracks,cells`。单元格包含原始标记、标签和解析出的画张或 null。 |
| `timeline.edit` | `revision,timeline,bank,track,frame,op,drawing?` | 在实际摄影表中执行 `assign`、`blank` 或 `remove`，遵循原生锁和时序历史。 |
| `timeline.select` | `timeline` | 切换当前页，旧目标失效。 |
| `stage.get`、`stage.key` | 查询或 `revision,node,axis,frame,value,interpolation` | 读取实际舞台或修改摄像机等节点的一个运动通道。 |
| `light.get`、`light.list`、`light.page` | `table?,owner?,scope?,revision?` 等 | 查询登记、隐藏行、作画张、跟踪规则或翻页变换。 |
| `light.batch`、`light.follow`、`light.align` | `revision` 及操作参数 | 按登记号编辑本张和通用透光台，批量跨画张设置，跟踪相邻张或固定张，按中割比分配相对变换。 |
| `document.content`、`document.setContent`、`document.transform` | `target` 及类型参数 | 通过原生文字、画框、消失点和图像变换流程修改画稿。 |
| `timeline.editSheet`、`timeline.writeCells`、`film.edit`、`media.update` | `timeline,revision` 及操作参数 | 使用摄影表、版本和媒体各自的原生编辑接口。 |
| `workspace.get`、`workspace.action` | 查询或 `navigationRevision,id` 及相应版本 | 只允许在桌面宿主操作已授权且可用的原生控件。 |
| `commands.list`、`commands.run` | 查询或 `command,args` | 含启用状态的描述或原生与扩展操作。需要 `commands` 和目标权限。 |
| `actions.run` | `steps:[{command,args}]` | 顺序执行最多 256 条命令。首次失败时停止并标识失败步骤。已发布操作保留。 |
| `storage.get`、`storage.set` | `scope,key`，写入另加 `schema,value` | 调用者命名空间内的数据。值为 null 时删除。 |
| `file.import`、`file.export` | `plugin,id,version,path,options` | 探测有界输入或编码到新路径。需要 `formats`、文件权限和目标读写权限。 |
| `events.read` | `cursor?,limit?` | 读取[事件日志](production.md)。扩展在发布后、原编辑结束时消费事件。 |
| `project.drawings` | `offset?,limit?,revision?` | 核对修订的画张分页，包含未曝光的画稿。 |
| `timeline.media`、`timeline.preview` | 查询范围和可选的扩展请求 | 提示信息、批注、采样值、参考帧或播放列表。 |
| `timeline.plan`、`timeline.move`、`timeline.newDrawing` | 页、修订、表别和操作坐标 | 按完整曝光段移动。复制、迁移及相应的历史重放还要取得文档权限。 |
| `image.start`、`image.apply` | 扩展标识、目标和矩形，之后使用任务 ID | 在独立进程计算，经过核验后一次性提交到绘画平面。 |
| `file.probe`、`file.thumbnail` | 扩展标识、路径、可选配置和缩略图边界 | 签名置信度或有尺寸上限的 RGBA8 缩略图。 |
| `stream.open`、`stream.read`、`stream.write`、`stream.apply`、`stream.close`、`stream.cancel` | 模式与参数，后续使用流标识和数据包参数 | 按有大小上限的视频帧或 PCM 采样块编解码。仅在成功关闭后发布新文件。 |
| `services.call`、`resources.list`、`resources.read`、`checks.run`、`workflow.plan` | 带版本的扩展标识及输入 | 服务结果、带修订号的资源、检查项或命令建议。 |

完整的请求和返回值见[扩展接口](../../../sdk/providers.zh.md)。

### 命令身份

命令表示为 `{plugin,id,version}`。为原生命令保留插件 ID `star`，查找时不拼接插件 ID 和本地 ID。菜单、动作步骤、快捷键和录制均保留同一组三元信息。清单内的控件可简写为本地 ID，由扫描时解析。缺少对应版本时绑定不可用。命令描述用 `arguments` 将参数名映射到 `{type,title?,required?,min?,max?,choices?,default?}`。类型为 `boolean,integer,number,string`。分派前检查默认值和给定值。拒绝未知字段、必填项缺失、范围非法和不支持的版本。上一张、下一张、撤销、重做、钢笔、橡皮和油漆桶使用空参数表。每个步骤都受调用者有效权限限制。桌面命令缺少必填参数时打开表单。API 调用方直接提供全部必填值。

### 画稿编辑

目标包含 `session,drawing,generation,layer,plane` 和选区标识。用 `document.get` 取得。选区标识中包括不透明的视图代次。跟踪活动文档所有者、区域选区代次、蒙版变化计数、从 A 经 B 再回 A 的导航和时间轴变化。切张、修订、图层、平面或选区变化会令原输入失效。拒绝空曝、只读参考画张、被锁目标、浮动编辑或同时进行的原生手势。开始工作前查询 `editable`，提交时再检查。

```json
{
  "method":"document.edit",
  "params":{
    "session":"s1",
    "target":{"session":"s1","drawing":17,"generation":4,"layer":31,"plane":34,"selection":6},
    "label":"Set two layer properties",
    "operations":[
      {"op":"layer","id":31,"opacity":75},
      {"op":"layer","id":32,"visible":false}
    ]
  }
}
```

在一个独立画张上准备最多 256 项操作。`layer` 接受现有身份和变更字段 `name,visible,opacity,blend,alphaLocked,reference,draft,clipped,monochrome,tint,label,opacityMode,offset,translate`。`pixels` 接受 `x,y,width,height,offset`，偏移指向消息字节区。矩形尺寸为正，右下边界不含在内。可移植格式为非预乘 RGBA8，自上而下紧密排列，行宽 `4 * width` 字节。复制前验证所有行和范围。降低精度需要明确选择，否则返回不支持。`effect` 提供受支持的操作名和校验后的参数。节点顺序遵循[效果堆栈](../../../docs/zh/spider-effects.zh.md)。文字、蒙版、选区、新建图层和矢量拓扑使用理解目标格式的原生操作。列出每个支持的操作，遇到未知项则原子拒绝整批。

核对目标后通过[文档历史](../../../src/document/document.cpp)发布准备好的数据。准备或提交失败时恢复旧数据，重新计算受影响的预览。结构变化时随历史恢复选区。涉及多张画稿的动作分别返回结果。ATS 发布、绘画和时序编辑各自有独立的回滚边界。

原生终端和 `document.stroke` 要求 DGA 及文档读写权限。宽度 1 到 100 像素，64 位无符号颜色从低到高按红绿蓝和 Alpha 各 16 位排列。其他终端返回不支持。`document.history` 要求文档读写权限，检查实际画张历史目标，并协调桌面历史游标。下一步重放涉及其他领域时拒绝，不转发全局撤销。只授予绘画权限，穿插工作区编辑进行测试。

### 时间和身份

调用 `timeline.editSheet` 时，传入 `op: "track.append"` 和 `name` 可添加空列。可选的 `parent` 是 `stage.get` 返回的文件夹或摄像机 ID。传入 `op: "rename"`、`track` 和 `name` 可重命名已有列。两种操作都接受 `bank`（默认 `derived`），并要求提供当前的 `timeline` 和 `revision`。编辑后重新读取 `timeline.get`，用轨道索引定位。CLIP 的不同文件夹可以使用相同的显示名称。

轨道名必须是有效的文件夹名。保存工程时会同步更新关联文件夹。若已绑定 ATS，这两种操作还需要 `production.read` 和 `production.write` 权限。STAR 在保存工程时更新 ATS 的轨道结构，原有任务 ID 和分配保持不变。工程标识或轨道结构冲突时，STAR 会停止写入。

时序令牌综合摄影表代次、映射、时序、页、媒体和舞台修订。桌面舞台关键帧通过合成历史所有者（`App::commit_composition` 或等效操作）发布。`primary` 或 `derived` 表从零计数。一次最多查询 512 帧。延长曝光解析到源画张，空曝解析为 null。修改共享画稿影响所有引用。另行指定画张改变曝光。独立画张需通过工程所有者复制并分配新 ID。预览排序命令只改变工作区。实际编辑需要时间轴写权限和明确修订号。原生摄影表锁优先。预览叠加或插件轨道可以装饰摄影表而不改变曝光。

透光台的版本随当前画张、登记或显示设置改变。批量操作在发布前校验，失败时一并还原。用 `light.alignment` 预览，确认后用 `light.align` 提交相同参数和版本。桌面和 SDK 共用[对位计算](../../../src/studio/render/alignment.cpp)。跟踪规则绑定调用方和插件激活，翻张只保存当前页和通用表的回滚数据。

## 扩展项

每项描述声明 `kind,id,title,version?`。调用时提供本地 ID、类型和 `input`。返回数据形状如下。宿主在约定位置使用已支持的结果。其他插件和批处理客户端也能通过 `extensions.invoke` 使用同一契约。可发现某个扩展项与编辑器特定界面是否自动调用它相互独立。

| 类型和权限 | 输入 | 结果与使用 |
| --- | --- | --- |
| `input`、`processor`、`ruler`，需要 `tools` | `phase,points,modifiers,parameters` | 新采样列表。阶段为 begin、update、end、cancel。可用时附带压力、倾斜、时间和设备数据。 |
| `output`、`brush`、`selection`、`vector`，需要 `tools` | 处理后的点、笔刷参数和目标 | 候选笔触、区域、路径或编辑。宿主在应用前重新核对原目标。 |
| `overlay`、`cursor`、`widget`，需要 `ui` | 范围、比例、状态及可选命中或拖动 | 本地或画稿坐标下有界的绘制图元和命名动作。 |
| `filter`、`generator`、`blend`、`renderer`，需要 `filters` | RGBA8 图块、绝对原点、尺寸、参数及可选帧号和邻域 | 指定范围的输出图块。输入不变。预览、应用或导出前核对字节数。 |
| `format`、`codec`、`container`、`thumbnail`、`export`，需要 `formats` | `operation,media,options` 和数据 | 探测置信度、解码后的元数据与字节，或已编码的字节。格式负责容器结构，编解码器处理样本。 |
| `track`、`column`、`interpolation`、`playback`、`cue`、`review`、`onion`、`inbetween`，需要 `timeline.read` | 查询窗口内的实际单元格和解析结果、选项以及适用的提示信息 | 标记、采样值、播放列表、参考画张或曝光建议。时序发布另走有校验的操作。 |
| `resource`、`service`、`check`、`workflow`，需要 `services` | 提供方操作、查询、页码和版本 | 资源记录、服务结果、检查项或建议步骤。消费方决定是否提交。 |
| `command`，需要 `commands` | 类型化参数和上下文 | 结果或诊断。快捷键、动作步骤和批处理使用同一 ID。 |
| `event`，需要 `events` | 匹配声明主题且有权读取的日志项 | 确认。编辑留到后续用户命令，并抑制自身回传。 |

工具链依次运行输入、有序处理器、约束和输出。每一阶段使用版本化的 `{plugin,id,version}` 引用。首次失败时停止，取消时丢弃预览。只在释放时发布笔触。允许以原生钢笔作为终端输出，因此单独改变压力的处理器可以驱动原生钢笔。耗时处理避免每个硬件数据包都同步往返，使用批量数据或受信任的低延迟处理器。

通过 `tools.run {session,target,phase,chain,points,modifiers,parameters,color,width}` 处理一次交互。合成交互需要 `tools` 和文档读写权限。按调用者和会话单独捕获，与实际输入隔离。链是按顺序排列的版本化引用数组，末尾为输出或 `{plugin:"star",id:"pen",version:1}`。开始时捕获一个目标和不可变的链，更新和结束沿用同一绑定。取消、捕获丢失、模块停用或目标不匹配时丢弃。点为有序 `[x,y,pressure]` 三元组。处理器返回 `{points}`。终端输出提交候选 `{points,color,width}` 或 `{operations}` 和画张编辑数据。拒绝混合响应。手势累计最多 8192 点，每条链最多 16 个阶段。交互预览可丢弃，每个采样只应用一次。

实时和合成工具链都可用 `selection` 或 `vector` 作为终端。可选的 `axes` 与点一一对应。选区终端可以返回 `{selection:{op:"rectangle",x,y,width,height}}`。矢量终端可以返回笔触或 `{vector:{line,dx?,dy?,width?,spans?}}`。工作台按画稿坐标显示候选结果，沿用原生钢笔的视图变换。抬笔时通过原生所有者提交。

用 `document.capture {session,timeline,revision,sources}` 在具备 `document.read` 和 `timeline.read` 权限时捕获最多八个输入。每项为 `{bank,track,frame,x,y,width,height,halo,surface?}`，邻域宽度为非负像素值。所属线程解析实际曝光并连同邻域捕获当前栅格平面。拒绝空曝、不可用平面、越界扩边和总大小超过二进制上限的情况。按请求顺序返回紧密排列的图块、由 `{target,offset,bytes,width,height,surface}` 组成的 `sources` 数组和原时序修订。所属线程将快照传给任务，任务无需回调宿主。使用这些来源生成的编辑提供 `inputs:{timeline,revision,sources}`，沿用原始描述。发布前检查时序修订和每个输入的画张代次、图层、平面、选区标识。依赖缺失或过期时拒绝整个结果。指定 `composite` 可读取含矢量墨线的合成画面。

图像扩展可使用 PhotoSpider 或自行实现内核。STAR 内嵌[选定的 PhotoSpider 组件](../../../cmake/PhotoSpider.cmake)。外部内核通过消息边界工作，避免在编辑器里装第二套编译器或注册表。跨帧操作显式按帧接收输入，以源修订为缓存依据，编辑时使依赖的预览失效。视频、音频、打印和采集适配器可使用 `open,read,write,close` 流操作，提供方拥有句柄，携带时间戳并限制每个数据块大小。取消和卸载时关闭句柄。

## 工作台界面

UI 扩展使用语义位置。工作区隐藏位置时仍可通过扩展浏览器使用命令。按钮、滑杆、下拉列表和开关指定本地命令。滑杆要求有限的 `min,max,value` 和有序区间。下拉列表需要非空 `items` 数组和从零计的下标。宿主管理焦点、输入捕获、布局、缩放、无障碍标签、翻译和主题。自定义控件返回图元并接收归一化事件。

| 位置或类型 | 作用 |
| --- | --- |
| `star.panel.tools`、`star.panel.inspector` | 扩展原生工具和属性控件。 |
| `star.panel.layers.header`、`star.panel.layers.footer` | 在图层列表上下添加控件。 |
| `star.panel.timeline.header`、`star.panel.assignments.footer` | 添加轨道和制作操作。 |
| `star.canvas.overlay`、`star.workspace.statusbar` | 绘制临时几何或显示状态。 |
| `panel` | 命名面板，控件通过本地 ID 指向面板。按插件和面板 ID 持久保存位置。 |
| `menu`、`toolbar`、`shortcut` | 引用稳定命令和可选绑定。尊重用户覆盖。 |

控件和画布叠加接收 `{bounds:[x,y,w,h],scale,phase,x,y,modifiers}`，阶段为 paint、down、move、up 或 cancel。返回 `{primitives,capture?,command?}`。支持最多 1024 项有限且经过裁剪的线段或矩形 `{kind,points:[x1,y1,x2,y2],rgba}`，颜色为无符号 32 位 RRGGBBAA。只有范围内的按下事件能获得捕获。宿主将后续移动和释放发给同一控件，焦点丢失时取消，卸载时解除捕获。只有允许的用户事件才能触发校验后的命令。绘制事件不编辑内容。

默认采用追加。声明 `replace:true` 需要 `ui.override` 和宿主明确标为可替换的位置。拒绝冲突替换。保留原生布局，卸载、故障或用户重置时恢复。紧急管理和信任提示不可替换。明确可替换的完整面板也使用同一区域契约。对话框、拖放、剪贴板类型、上下文菜单、提示、色板和图标包使用宿主管理的数据，无需原生窗口指针。

## 存储与降级

按调用方、作用域与本地键保存数据。`scope:"session"` 随镜头关闭失效，`scope:"user"` 存储本地偏好。使用 `scope:{kind,project,owner}` 时，要求 `production.read` 和当前关联的 ATS 工程 ID。`project` 作用域的所有者为同一 ID。`person` 或 `task` 作用域要求存在指定 ID 的人员或唯一匹配的任务，显示画号可以重复。值保存在调用方的本地偏好目录中，独立于 ATS 文件。每个持久值都携带模式编号。未绑定的作用域及运行时序号无法标识持久数据。图层专有数据使用 Spider 对象。

在 [SpiderFile](../../../src/studio/media/spider.hpp) 中保留带版本的应用扩展，按命名空间保存对象映射。逐字节保留其他扩展和未知载荷。第三方对象或效果保存已生成的回退图层和原参数。原图或可逆源与回退结果分开保留。插件缺席时显示回退结果，标记参数不可编辑。显式栅格化可解除绑定。转换到其他容器前报告无法保留的内容。插件停用后重新打开并再次保存，仍要保留载荷。

### 对象绑定和并发保存

在符合条件的当前 RGBA 平面上，用 `document.edit` 中的 `{op:"object",action:"create",type,schema,value,offset}` 创建对象。宿主生成持久对象 ID 并按当前调用者绑定插件所有者。`value` 为插件的版本化私有数据。`offset` 指向完整的替换平面。在独立 DocumentData 的图层中一起捕获原始 RGBA 源和绑定。`action:"update"` 要求 `id` 和所有者匹配，一起替换参数和回退外观，保留原始源。`action:"detach"` 保留可见像素并解除绑定。`object.get {session,target}` 向所有者返回 ID、类型、模式、值和源字节。其他使用者只能看见绑定元数据和回退外观。要求存储和文档权限。修改前拒绝超限源或无效替换数据。

对象和回退外观使用同一条画张历史、修改代次、撤销和重做以及保存快照。重排时绑定跟随图层。复制时须生成新对象 ID 或明确只复制回退栅格。编码解码均拒绝重复的所有者与 ID 组合。在 Spider XTRA 索引 `0x5354415253444b32` 保存版本化映射。各记录把持久 ID 映射到仅在本次冻结快照内有效的图层顺序，解码时重新绑定。每次保存都从捕获数据重建该索引，含最后一个对象被解除绑定的情况。保留其他索引。若索引已被不兼容数据占用则拒绝覆盖。较晚完成的保存可更新已存快照，不得把后续编辑标为已保存。测试解除绑定后撤销、更新期间保存、图层重排、重复 ID 和缺失插件。

## 失败边界

仅声明当前宿主已安装的路径。无界面宿主排除工作台操作。插件返回未知结构、过大图块、NaN、过期结果或非法路径时不得发布。同步滤镜可能延迟输入，大区域使用可取消任务。原生图层、时序、制作和插件操作分别保留自己的撤销和发布范围。
