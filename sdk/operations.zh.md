# STAR SDK 方法

[English](operations.md) · [镜头编辑接口](editing.zh.md) · [构建和启动](README.zh.md) · [扩展接口](providers.zh.md) · [远程画卡](remote.zh.md)

## 第一次调用

通过 `star_host_v2::call` 传递 UTF-8 JSON 对象。外层为非空对象，`params` 也必须是对象。二进制数据单独传递。响应接收器取得结果对象和可选字节。

```json
{"method":"project.get","params":{}}
```

后续镜头操作携带返回的 `session`。`system.describe` 无需会话，返回权限、可用方法、界面位置、编辑操作和上限。操作画稿时先调用 `document.get`，原样传回完整的 `target`。空曝、切换视图、修改画张、图层、平面、蒙版或选区都可能让原目标过期。时序编辑使用 `timeline.get` 或 `stage.get` 返回的当前 `revision`。

Python 客户端自动在请求中附上会话。以下示例使用开启 `commands,document.read,document.write` 的示例宿主，在内存中编辑一次再撤销。将 `PYTHONPATH` 指向安装前缀下的 `share/star-sdk/python`，使用与宿主相同的 `STAR_SDK_TOKEN`。

```python
from star_sdk import Client

star = Client(41972, "demo.inspector")
drawing = star.request("document.get")
target = drawing["target"]
edit = star.request("document.edit", target=target, label="Set opacity",
                    operations=[{"op": "layer", "id": target["layer"], "opacity": 65}])
star.request("document.history", target=edit["target"], redo=False)
```

| 状态 | 含义 |
| --- | --- |
| 0–4 | `RETAS_OK`、`RETAS_INVALID`、`RETAS_DENIED`、`RETAS_STALE`、`RETAS_FAILED` |
| 5–9 | `STAR_CONFLICT`、`STAR_BUSY`、`STAR_UNSUPPORTED`、`STAR_CANCELLED`、`STAR_LIMIT` |

状态 3 要求丢弃旧目标。状态 5 要求把当前状态与用户意图进行核对。状态 6 表示需要等编辑器空闲并重新检查前置条件。回调中断时，之前的操作可能已经提交。再次写入前先检查状态。

## 注册扩展项

清单包含 `abi:2`、`id`、`title`、`library`、`capabilities` 及非空 `contributes` 数组。ID 为 1 到 128 个 ASCII 字母、数字、点、下划线或连字符。`star` 留给原生命令。最多 512 项，每项包含本地 `id`、`kind`、`title` 和可选的正整数 `version`，默认 1。设置 `public:true` 允许其他模块或本地客户端直接调用。界面和通知项保持私有。用 `requires` 声明必需或可选插件。服务依赖还须给出 `id` 和精确的接口 `version`。安装包的 `ranges`、冲突和数字版本见[设置与打包](settings.zh.md)。批处理宿主应先启用必需的提供方。

每次调用方法为 `invoke`，参数为 `params:{id,kind,input,settings?}`。声明 `settings` 的模块会收到自身已解析的 `{version,values}`。可选的 `settings.changed` 订阅需要 `ui` 和 `events`，回调没有编辑器操作权限。`system.describe` 会列出支持的控件、声明结构版本、字节上限以及是否有设置界面。扩展项描述决定回调用途。命令和服务通过自身权限与发起者权限的交集调用宿主。通知和计算阶段只读。独立任务不能回调编辑器。循环和自身重入会失败。嵌套调用最多八层。

| 权限 | 可注册类型和接入位置 |
| --- | --- |
| `commands` | `command` 提供稳定的菜单、快捷键和自动动作目标。可选的 `arguments` 将参数名映射到 `{type,title,required,min,max,choices,default}`，只有类型必填，支持 `boolean,integer,number,string`。 |
| `ui` | `panel,button,toggle,slider,dropdown,widget,overlay,cursor,menu,toolbar,shortcut`。选择受支持的位置或本地面板 ID。控件指向本地 `command`。追加的按钮还可改用 `settingsPanel` 指向已声明的设置页。开关发送布尔 `value`，滑杆发送数值，下拉框发送从零计的整数。 |
| `tools` | `input,processor,ruler,output,brush,selection,vector`。在工作台选择工具阶段，或组装合成手势链。 |
| `filters` | `filter,generator,blend,renderer`。通过桌面滤镜菜单在普通 RGBA8 平面上预览处理结果。 |
| `formats` | `format,codec,container,thumbnail,export`。静态图像使用文件菜单，流式编解码器或封装扩展声明 `stream:true`。 |
| `timeline.read` | `track,column,interpolation,playback,cue,review,onion,inbetween`。摄影表菜单支持预览和跳转。 |
| `services` | `resource,service,check,workflow` 提供特定操作，例如素材目录、审片、模型推理或交付检查。 |
| `events` | `event` 订阅一个主题，还要申请相应领域的读取权限。 |

直接调用时使用 `extensions.list {kind?}` 和 `extensions.invoke {plugin,id,version,input}`。命令可以通过 `requiresGrants` 从清单中选出额外的必需权限。即使经动作或另一服务调用，调用者也必须持有全部列出的权限。宿主按这些权限过滤可发现的命令。

### UI 和动作

未指定位置的工具栏项进入工具面板。桌面菜单和控件命令缺少必填参数时，根据声明的名称、类型、选项和默认值显示表单。用户可以取消，切换镜头或停用模块会丢弃表单。桌面自动动作遇到必填表单会停下，后续步骤不再执行。API 请求自行提供参数，字段缺失时返回校验错误。

可用位置为 `star.panel.tools`、`star.panel.inspector`、`star.panel.layers.header`、`star.panel.layers.footer`、`star.panel.timeline.header`、`star.panel.assignments.footer`、`star.canvas.overlay` 和 `star.workspace.statusbar`。使用 `ui.override` 和 `replace:true` 替换允许的工具、检查器或图层区域。图层头部负责外观控件，尾部负责图层操作。插件缺失或替换失败时恢复原生控件。停靠扩展面板记住插件和面板 ID。快捷键默认值使用一个字符和修饰键掩码，用户设置优先。

自定义控件接收 `bounds:[0,0,width,height]`、缩放比例、阶段、x、y 和修饰键。绘制时返回 `{primitives:[{kind,points,rgba}]}`。最多 1024 个裁剪后的图元，使用 `line` 或 `rect`、两对端点和打包的 RRGGBBAA 整数绘制线段或填充矩形。按下时返回 `{capture:true}`，释放时返回本地 `command`。叠加坐标相对于画布视口。

`commands.list` 返回命令引用。`commands.run` 接受 `command:{plugin,id,version}` 和 `args`。原生版本 1 命令为 `previous,next,undo,redo,pen,eraser,bucket`。切换工具需要工作台。`actions.run` 最多执行 256 个 `{command,args}` 步骤，失败时保留此前编辑。错误标识从零计的失败步骤。

## 画稿、动画和文件

以下方法均需 `session`。画稿操作需要 `document.read`，修改另需 `document.write`。坐标单位为像素，区间左闭右开，下标从零计。目标是修订校验数据，与 ATS 任务 ID 分开。 查看[镜头编辑接口](editing.zh.md)，了解原生工具参数、平面内容、蒙版、画框、摄影表、胶片、媒体与工作台的读写方法。

| 方法 | 其他参数及行为 |
| --- | --- |
| `document.get` | 返回尺寸、DGA 标识、图层、组、平面、蒙版、效果与选区状态、可编辑性、历史标记、目标和游标。 |
| `document.read` | `target,x,y,width,height,surface?` 读取当前 RGBA8 栅格矩形或 `composite` 合成画面。行从上到下，非预乘 Alpha，每像素四字节。 |
| `document.capture` | `timeline,revision,sources` 读取最多八项 `{bank,track,frame,x,y,width,height,halo,surface?}`。需要 `timeline.read`。结果提供每个输入的偏移和长度。 |
| `document.snapshot` | `target` 返回带已生成外观的 Spider 快照，排除插件私有对象。 |
| `document.edit` | `target,label,operations,inputs?` 在一个独立画稿上提交最多 256 项操作。派生编辑把捕获的元数据作为 `inputs`。任一项失败则拒绝整批。 |
| `document.history` | `target,redo` 仅重放画张历史。工作台拒绝跨过其他类别的历史。 |
| `document.stroke` | `target,points,color,width` 应用一笔原生 DGA 钢笔。采样为 `[x,y,pressure]`，颜色使用 ABI 1 打包方式。 |
| `document.layer` | `target,op`。`select` 携带图层和平面 ID，`create` 或 `group` 携带名称，`move` 或 `duplicate` 携带父组和间隙，`lock` 携带布尔值，`delete` 删除。蒙版操作有 `mask.add,mask.update,mask.toggle,mask.invert,mask.remove`。其他切换为 `alpha.toggle,reference.toggle,draft.toggle`。 |
| `document.selection` | `target,label,op`。使用 `all,clear,invert`，或 `rectangle` 加 x、y、宽、高。 |
| `document.vectors` | `target,offset?,limit?` 返回以图层像素表示的 DGA 线、曲段和用参数与比例对表示的线宽节点。线号仅在该画张修订内有效。 |
| `document.vector` | `target,line,label` 和可选的 `dx,dy,width,spans` 通过原生矢量历史修改现有线条。 |
| `tools.run` | 需要 `tools`。传入 `target,phase,chain,points,modifiers,parameters,color,width`。用 begin、update、end 传入新采样，或用 cancel 取消。链最多含 16 项版本化引用。原生终端为 `{plugin:"star",id:"pen",version:1}`。 |

图层编辑使用 `{op:"layer",id,name?,visible?,opacity?}`。写像素使用 `{op:"pixels",x,y,width,height,offset}`，偏移指向附带的字节片段。锁定 Alpha 或不支持的格式会拒绝替换。调用者提供已考虑选区覆盖的替换像素。`effect` 操作按名称和参数数组添加内置节点，需要 `filters`。

插件对象使用单平面普通 Spider 绘画图层和单独一次 `object` 操作，还要申请 `storage`。创建时传入 `action:"create",type,schema,value,offset`，偏移指向完整替换栅格。从 `document.get` 读取绑定 ID。所有者用 `object.get {target}` 取回参数和原始数据。按 ID 更新时传入新参数和完整回退外观。按 ID 解除绑定只保留可见栅格。对象表最多 128 MiB，每个对象可保留 16 MiB 源和 256 KiB JSON。无法保留绑定的工作文件转换会被拒绝。显式栅格交付副本可能丢失绑定。

用只有一个 RGBA8 平面的 Spider 画稿打开 Drawing lab 面板。将 **Spider negative (%)** 设为 100，保存，停用插件并重新打开，仍会显示负片。重新启用插件，把滑杆设为零即可恢复原始颜色。这个示例使用 `negativeMix` 命令。即使在未启用插件时保存过，也始终从保留的源图重新计算。

实时笔触阶段接收初始采样、有序的批量采样和结束标记。每个输入点对应一个输出点。实时输出或笔刷在开始时确定颜色和宽度，之后保持稳定。编辑器管理抬笔、预览和取消。可选的 `axes` 中每项为 `[tiltX,tiltY,rotation,timeNs]`，提供时要保持与采样逐点对应。扩展还会收到 `interaction`、已捕获的 `target` 和 `paper` 中的画纸尺寸。

合成手势链、实时选区和矢量终端收到累计采样，上限为 8192 点。选区返回 `{selection:{op:"rectangle",x,y,width,height}}`，也可使用 `all,clear,invert`。矢量终端用 `{vector:{line,dx?,dy?,width?,spans?}}` 编辑指定路径，或用 `{points,color,width}` 创建一笔 DGA 线条。合成手势输出还可提供 `{operations}` 及字节。宿主只在有效手势结束时提交。

### 时序

`timeline.read` 用于时序、舞台和透写台查询。修改还需要 `timeline.write`。选择 `primary` 或 `derived`。预览替换不会更改实际单元格。

`project.drawings`、`timeline.media`、`timeline.preview`、`timeline.plan`、`timeline.move`、`timeline.newDrawing` 及复制和修剪所需权限见[扩展接口](providers.zh.md)。

- `timeline.get {bank,track,first,count}` 读取最多 512 格、页名、帧率、轨道锁和修订。`timeline.edit {revision,timeline,bank,track,frame,op,drawing?}` 支持 assign、blank 和 remove。`timeline.history {revision,timeline,redo}` 使用时序历史。
- `timeline.select {timeline}` 切换页面。`timeline.create {revision,name,frames,fps,copy,bank}` 创建并选中页面。
- `stage.get {}` 返回实际舞台树。`stage.key {revision,node,axis,frame,value,interpolation}` 设置关键帧。通道为 `x,y,scale,angle,opacity,scaleY,pivotX,pivotY`。插值为 `hold,linear,bezier`。`stage.edit` 接收修订和操作。可添加命名文件夹、带宽高的摄像机或带表别和轨道的画稿。移动节点时指定父组和目标前的节点，也可解散组。
- 透光台的本张和通用登记、跨画张批量编辑、按间隔跟踪、四点对位、参考张导入以及 `light.changed` 见[镜头编辑接口](editing.zh.md)。对单行操作使用 `scope,drawing,registration`，写入时回传透光台版本。

### 任务、文件和状态

`job.start {plugin,id,version,input}` 同时需要提供方对应权限和 `jobs`。新子进程接收数据。`job.poll {job}` 查询状态和最终输出。`job.cancel` 取消，`job.release` 释放。每个镜头最多保留四项，含未释放的结果。超过 300 秒未收取的任务会在宿主轮询时过期。结果只应用于原先捕获的目标。

`file.import` 和 `file.export` 接收 `plugin,id,version,path,options`，都需要 `formats`。导入还需 `file.read` 和文档读写权限。提供方先探测前 4096 字节，再将文件解码为尺寸匹配当前平面的非预乘 RGBA8 图块。导出需要 `file.write` 和文档读取权限，将当前平面编码到新路径。二进制输入或输出最多 16 MiB，保留已存在的文件。

`storage.get {scope,key}` 和 `storage.set {scope,key,schema,value}` 需要 `storage`。模式编号为正，键为 ID。值为 null 时删除。会话值随镜头关闭失效。用户值需要偏好目录。与画稿绑定的持久数据使用 Spider 对象。不支持的作用域返回状态 7。

按工程持久保存数据时传 `scope:{kind,project,owner}`，还需 `production.read`。工程 ID 必须匹配当前 ATS。类型为 `project` 时所有者为同一 ID，`person` 或 `task` 使用已有人员或唯一匹配的任务 ID。数据保存在本地偏好目录，按调用者隔离。无界面宿主使用 `--sdk-state directory` 开启持久存储。路径中各项 ID 最长 120 个 UTF-8 字节，每项值连同模式包装上限为 256 KiB。

[扩展接口](providers.zh.md)说明 `image.start`、`image.apply`、`file.probe`、`file.thumbnail`、`stream.open`、`stream.read`、`stream.write`、`stream.apply`、`stream.close`、`stream.cancel`、`services.call`、`resources.list`、`resources.read`、`checks.run` 和 `workflow.plan`。JSON 客户端调用 `job.poll` 时使用 `metadataOnly:true`。

## 制作管理和外部同步

`production.read` 启用 `production.get` 和 `production.resolve`。快照含工程 ID、修订、游标、人员、任务及统计。延长与重复曝光共用同一任务。用 `revision,timeline,bank,cells:[{track,frame}]` 解析最多 512 个指定单元格。`project.seek` 使用运行时画张 ID 或表别、轨道和帧，需要 `commands`。权限允许时，`project.get` 返回可见画张、选区和匹配的任务。

修改需申请 `production.write`。用 `production.attach {path?,project?}` 和 `file.read` 关联已有附属文件。指定工程 ID 时，文件中的 ID 必须匹配。省略路径会按现有工程 ID 刷新已关联文件。文件内容逐字节相同时保留当前修订。用 `production.create {request,path?}` 创建，显式指定路径还需 `file.write`。附属文件缺少工程 ID 时用 `production.identify {request,revision}`。`production.people` 需要工程、请求、修订和 `person:{id,name,color}` 或 `remove:id`。存在使用中或已退役分配的人员不可删除。

```python
from star_sdk import Client

star = Client(41972, "sheet")
snapshot = star.production()
person = snapshot["people"][0]["id"]
tasks = [row for row in snapshot["tasks"] if row["matched"]][:15]
if tasks:
    star.patch(snapshot, {row["id"]: {"assignee": person} for row in tasks})
```

这个写入示例要求已关联带工程 ID 和至少一位人员的 ATS。它分配前 15 个匹配的任务。`{"assignee": None}` 取消分配，`{"complete": False}` 取消勾选。直接调用 `production.patch` 时传入 `project,request,changes`。每项为 `{id,if,set}`，`if` 和 `set` 字段集合相同。只比较更改的字段。冲突会拒绝整批。每批 1 到 500 个独立任务 ID，序列化的发布意图最多 128 KiB。查询 `production.status {request}` 直到完成或失败。保留请求键用于恢复。每个镜头保留最近 128 条终态回执。

使用 Python 客户端的 `IdMap` 将原生工程、人员和任务 ID 与对端标识绑定。在对端保存 `rows()`，恢复时传给构造函数。导入拒绝有歧义的反向映射。改号时保留任务 ID 并载入匹配的时序。旧会话不能写入新打开的副本。

监听器每条 TCP 连接接收一行 UTF-8，最大 1 MiB。发送带 ID、方法和 `params:{token,client,args}` 的 JSON-RPC 2.0 对象。收发二进制内容时在 `params` 中增加 `bytes`，遵循[二进制传输规则](editing.zh.md#传输二进制数据和订阅变更)。通过 `events.read {cursor?,limit?}` 或 `Client.changes` 订阅。日志保留 256 条记录。遇到状态 3 时重新获取快照。`Client.reconcile` 在返回刷新数据前核查工程身份。调用客户端可通过 `client:<name>` 识别自身来源。原生控件为 `star`，模块为 `plugin:<id>`。反向操作有独立请求 ID。

Python 发布操作丢失回执时，`UncertainPublication` 保留 `request_id` 和 `session`。重发前用该请求 ID 和原会话查询 `Client.receipt`。会话变化后要先核对当前状态。

### 为一个镜头连接外部程序

已启用的插件取得 `companion`、`file.read` 和 `production.read` 后，可以为工程包外已保存且带工程 ID 的 ATS 调用 `companion.open {session,client,reuse?,operations?}`。宿主绑定临时 IPv4 回环端口，返回 `{port,token,session,project,path,sheet}`。请仅向目标程序私下传递凭据，避免写入命令行、日志、设置或公开命令结果。[高级摄影表插件](advanced-time-sheet/README.zh.md) 使用子进程专属环境，编辑器启动时即清除传入的环境变量。

使用约定的客户端名和上述 JSON-RPC 格式。默认方法为 `system.describe,project.get,project.drawings,project.seek,production.get,production.resolve,production.attach,timeline.get` 和除导入外的透光台操作。`production.attach` 只能刷新当前 ATS。开启连接时可用 `operations` 数组逐项委托 `events.read,light.import,production.patch,production.people,production.metadata,production.status`。方法仍需发起插件具备对应的底层权限。无法通过此连接执行任意命令或修改曝光。事件来源为 `companion:<activation>:<client>`。

每个镜头最多同时保留四条联动连接，每个插件实例一条。重新建立连接会使旧凭据失效。传入 `reuse:true` 且同一连接仍有效时，宿主返回 `{existing:true}`，不重复返回凭据。首次连接限时 60 秒，之后闲置 15 分钟失效。调用 `companion.close {session}` 可撤销连接。停用插件、关闭镜头或更换关联也会终止连接。命令行客户端不能创建联动连接。

## 保存事件与远程任务

设置 `STAR_REMOTE_OUTBOX` 指向私有目录。用 `ui,commands,document.read,events,file.read,file.write` 启用[远程画卡任务](examples/remote.cpp)。通过桌面表单或版本 1 的 `bind` 命令将当前画张绑定到个人分支，提供 `asset,branch,base`。

普通画张保存向订阅模块发送 `document.checkpoint`。开始消息冻结资产绑定。工作线程编码独立 Spider 快照。分块事件携带 `id,session,drawing,generation,offset,size,final`，每块最多 1 MiB。每个镜头最多排队四次捕获。检查点报告保存意图，与本地文件是否发布相互独立。卸载或退出会中断未完成的捕获。只消费包含完整 `checkpoint.json` 的目录。

插件保存 `drawing.spider` 和 `checkpoint.json`。手动提交或完成保存后闲置 30 秒会单独排队 `commit.json`。观察到新编辑后，重新保存前暂停提交。[本地参考端](remote.zh.md)演示回执、离线重放、分支、校验后合并和恢复。网络适配器自行提供认证和传输。
