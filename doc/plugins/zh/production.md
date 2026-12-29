# 制作管理、同步与外部软件接入

[English](../production.md) · [架构](README.md) · [分派](abi.md)

richard 的[高级摄影表插件](../../../sdk/advanced-time-sheet/README.zh.md)与原生任务面板使用同一份 ATS。制作人员一次分配 A1 到 A15。STAR 在原有画布、摄影表、时间轴和任务面板显示分配结果。在 STAR 勾选或取消勾选 A3 后，另一端同步更新。Windows 编辑器与 STAR 核对同一会话、工程 ID 和附属文件。其他桌面平台可通过插件面板手动刷新已保存的律表。

## 身份和快照

| 键 | 来源和有效期 |
| --- | --- |
| `session` | 打开镜头时的不透明令牌。每次连接或焦点变化后从 `project.get` 取得。 |
| `project` | ATS 的 `ProjectId`。移动和改名时保持。独立副本需新 ID 和明确的重新映射。 |
| `person` | 工程内的 ATS `People[].Id`。姓名和颜色可变。 |
| `task` | ATS `DrawingAt` 指向的 `Layers[].Drawings[].Value.Id`。同一 ID 改号后保持关联。 |
| `drawing` | 画稿的运行时 DrawingId。通过匹配的曝光解析。多个任务可能共用一个文件。 |
| `cursor` | 内存日志的 `{epoch,seq}`。消费方应用事件后持久保存。 |

对端使用不同 ID 时，以对端、工程、类型和原生 ID 建立一一映射，导入时核对反向关系。不得按显示编号猜测匹配。旧版附属文件缺少工程 ID 时允许本地检查。同步写入前需要显式调用 `production.identify`，通过有前置检查的写入器保存 ID。改号后摄影表尚未同步时，任务标为不匹配，直到两端编号一致。不得静默重新分配。

使用 [Production::tasks](../../../src/studio/project/production.cpp)、[WorkReport](../../../include/retas/studio/production.hpp) 和[原生任务面板](../../../src/studio/app/work_panel.cpp)定义任务范围、统计、原画与动画分类及完成状态。同一 ID 的延长曝光和多次出现只计一次。编号相同、ID 不同的任务独立保留。同一文件对应多个任务时，需要指定曝光或明确的任务 ID。

## 接口

首次 `project.get` 后，所有工程操作携带 `session`。所有已启用调用者可用 `project.get` 取得初始会话。默认只返回 `session`。具有 `document.read`、`timeline.read`、`production.read` 或 `commands` 才返回画张身份和空曝，具有 `timeline.read` 或 `production.read` 才返回时序和选区，仅 `production.read` 可以取得 ATS 身份和当前任务。跳转需要 `commands`，返回同样过滤后的上下文。制作管理读取需要 `production.read`，写入还需要 `production.write`。宿主核对焦点、占用中的任务及受影响的摄影表。下表仅列其他参数。写入请求拒绝未知字段。

| 方法 | 参数 | 返回或操作 |
| --- | --- | --- |
| `project.get` | `offset?,limit?,selectionRevision?` | `session,drawing,blank,timeline,frame,track,bank,selection,project,task`。选区包含摄影表边界或时间轴选中单元格。空曝和未绑定状态分别标识。 |
| `project.seek` | `drawing` 或 `bank,track,frame` | 当前上下文。跳转需要 `commands`。 |
| `production.get` | `offset?,limit?,revision?` | `project,revision,cursor,people,tasks,totals,note,total,next`。默认每页 100 条，最多 500 条，后续页要求相同修订。 |
| `production.resolve` | `revision,timeline,bank,cells:[{track,frame}]` | 按顺序用当前分配表解析 1 到 512 个单元格，每格返回 `state,id`。 |
| `production.report` | `revision?,track?` | 返回按轨道汇总的工作量、负责人统计和指定轨道的转写提示。 |
| `production.metadata` | `project,request,revision,note?,mouth?` | 按版本修改备注或各轨口型标志，使用同一 ATS 发布队列。 |
| `production.attach` | `path?,project?` | 核对时序、图层顺序和可选的工程 ID 后关联。省略路径会刷新带工程 ID 的现有 ATS。内容不变时保留当前修订。需要 `file.read`。 |
| `production.create` | `request,path?` | 按当前摄影表生成新附属文件。指定路径需要 `file.write`。 |
| `production.identify` | `request,revision` | 仅在缺少工程 ID 时生成并写入。 |
| `production.people` | `project,request,revision` 和 `person:{id,name,color}` 或 `remove:id` | 新增、改名、修改颜色或删除未使用人员。颜色为 `#RRGGBB`。 |
| `production.patch` | `project,request,changes` | 一次有条件地发布 1 到 500 个不同任务的修改。 |
| `production.status` | `request` | 调用者自己的回执，包含 `state,status` 及诊断或新修订。 |
| `events.read` | `cursor?,limit?` | `cursor,events,more`。需要 `events` 和相应领域的读取权限。 |

指定动画表曝光时，通过 `Production::progress` 解析延长曝光。匹配时返回 `matched` 和任务 ID，空曝返回 `blank`，绑定不一致或原画表返回 `unmatched`。只有文件信息且存在多个候选任务时返回 `ambiguous`。未解析的 ID 为 null。当前任务要求光标处已绑定且匹配当前画张，未绑定时明确报告。摄影表选区为包含两端的矩形。时间轴离散选区使用 `project.get {offset,limit,selectionRevision}` 分页，每页最多 512 对坐标，`next` 返回后续偏移。选区变化时拒绝后续页。

任务包含 `id,label,track,name,first,uses,starts,matched,role,nativeLabel,origin,sources,redraw,assignee,complete,locked,ambiguous`。轨道和帧从零计。分类为 `key`、`inbetween` 或 `unknown`。锁定只约束转换时的编号。匹配的任务仍可修改负责人和完成状态。过长的起始帧列表可以省略或分页，必须明确标识后续数据，不得静默截断。

制作修订覆盖 ATS 源和绑定、当前时间轴、摄影表内容和画张映射。切页、重新映射、撤销或重新加载会使旧页失效，视图变化时追加重置事件。即使缩到最小分页，人员、备注或单项任务仍然过大时返回 `STAR_LIMIT`，不得把错误当作空名单。

每个修改字段都带原值和期望值。下例修改两个任务。调用时使用实际 ID 和当前会话。

```json
{
  "method":"production.patch",
  "params":{
    "session":"s1","project":"cut-17","request":"assignment-41",
    "changes":[
      {"id":"task-1","if":{"assignee":null},"set":{"assignee":"artist-2"}},
      {"id":"task-3","if":{"complete":true},"set":{"complete":false}}
    ]
  }
}
```

缺省字段保持原值。负责人设为 null 取消分配。非空负责人必须存在。完成状态只接受布尔值。`if` 与 `set` 的字段集合必须相同且非空。检查当前源数据和原生摄影表里的每个任务。当前值已经等于目标值时按幂等操作处理。其他情况下，当前值与原值不同则在写入前返回 `STAR_CONFLICT`，附上 ID、字段和当前值。不同字段可合并。若 STAR 之外的程序修改了整份文件，即使双方修改不同字段也触发原有文件条件检查，需重新关联后核对。

## 发布与恢复

```text
  原生任务控件 --------------+
                             +--> 校验 -> 每个镜头一个 work_job
  SDK 修改 -> 检查回执 ------+                     |
           |                                  冻结源和编辑
           +-- 重复 -> 返回原状态                   |
                                           有条件地写入 ATS
                                           /              \
                                      文件冲突或失败    finish_production
                                         |                /           \
                                      失败回执         源已改变        已安装
                                                         |              |
                                                      需重新加载     事件和回执
```

原生面板中尚未提交的分配草稿也遵循相同比较。选择草稿目标时按稳定任务 ID 捕获两个字段原值。启动工作线程之前只检查将要写入的字段。对端更改了同字段且目标值不同时使草稿失效，保留不同字段的修改。已选人员 ID 与当前列表行不符或 ATS 绑定改变时使草稿失效。原生写入先完成时，对端须重新检查原值。两种次序都要测试。

在 `WorkEdits` 中增加按 ATS 任务 ID 保存的可选负责人和完成状态，与原生统一批量编辑分开，同时加入有条件的工程 ID 初始化字段。`Production` 提供存储 ID 的读取接口。拒绝统一修改与逐任务修改混用，校验所有涉及的 ID，在同一个源副本上应用所有字段。写入前校验生成的 ATS。初始化工程 ID 时检查修订，且原 ID 必须缺失或为空。

把所有编辑合并到一次 [Project::save_production_async](../../../src/studio/project/storage.cpp) 请求中。保留未知 ATS 属性和已退役条目。所属线程调用 `finish_production`，刷新原生筛选和界面。`pending` 表示已接收任务。文件写成功而内存源已改变时返回失败回执，要求核对，不自动重放。镜头忙时拒绝第二个写入者。打包工程遵循 STAR 原有的包发布规则。

请求键的作用域是会话和已认证客户端或模块。每个镜头至少保留最近 128 条回执和所有未完成回执。同键同参数返回原回执，参数不同则冲突。回执被淘汰、程序重启或会话丢失后，先读取状态再判断是否需要新请求。客户端应保留编辑意图直到发布结束。

成功发布后追加 `production.changed`，包含 `seq,origin,request,revision` 和变化记录，或用 `reset:true` 要求完整刷新。原生控件的来源为 `star`，客户端和模块的来源分别为 `client:<client>` 和 `plugin:<id>`。原生 `event` 扩展声明 `topic:"production.changed"` 或 `topic:"production.receipt"`，遵循[投递规则](abi.md#订阅)。订阅者确认自己发起的事件，不反向重复发送。取消勾选等反向操作是具有独立 ID 的新发布。文件发布不进入画张撤销。撤回分配时，以上次发布结果为前置条件发送反向修改。

每个镜头保留最近 256 条事件。无游标时从当前末尾开始。存在缺口、时期不符、序号超前或镜头变化时，重新获取快照。按同一修订分页，从第一页游标之后消费事件。快照失效时丢弃未完成的分页。跳过无权读取的事件，同时推进游标。长时间离线后按 ID 核对，也处理已删除项目。摄影表重新映射和 ATS 关联会使原有匹配失效并触发刷新。订阅以轮询游标实现，客户端两次读取之间可以断开。

## 插件启动的外部程序

启用的插件取得 `companion`、`production.read` 和 `file.read` 后，可通过 [`companion.open`](../../../sdk/operations.zh.md#为一个镜头连接外部程序) 申请由当前镜头持有的专用监听端口。在调用方权限内，宿主允许指定客户端读取任务、校验后刷新同一份带工程 ID 的附属文件、跳转画张和增删透光台登记。事件来源为 `companion:<activation>:<client>`。只有原生调用方收到临时凭据。插件可通过 `companion.close` 或卸载撤销连接。 启动方可显式委托 `events.read`、`light.import`、`production.patch`、`production.people`、`production.metadata` 和 `production.status`。委托范围始终受调用方授权约束。

Windows 编辑器校验文件修订后写入 ATS。STAR 只重新读取这一文件，并在替换内存中的制作数据前校验工程 ID。编辑器对照磁盘修订核查返回的快照。无需修改的任务回执反映内存中的值，无法证明外部程序没有改写文件。

## 本地协议

桌面或无界面宿主使用 `--sdk-port N --sdk-grants production.read,production.write,commands,events` 显式启用。在 `STAR_SDK_TOKEN` 中设置至少 32 字节、不可预测的共享密钥。启动时在模块加载、渲染进程或工作进程启动前读取并从进程环境中移除令牌，即使端点关闭也须清除。子进程环境须排除该令牌。验证常规子进程和独立任务均未继承令牌。只绑定 IPv4 回环。缺少凭据或权限名未知时拒绝启动。凭据不进入命令参数、响应和日志。只允许可信本地客户端使用。所有持有者共享配置的权限。客户端名用于区分回执和回传来源，无法认证不同用户。

使用受限的 JSON-RPC 2.0 协议。每条 TCP 连接处理一个请求和一个响应。请求头是至多 1 MiB、以换行结尾的 UTF-8 对象，传入字符串或整数 ID、方法和 `params:{token,client,args,bytes?}`。客户端名和请求键使用原生 ID 格式。响应回显 ID 并返回 `result` 或 `error:{code,message,data}`。应用错误码为 `-32000 - status`，同时携带 `data.status`。省略 `bytes` 时只交换 JSON。指定时按[消息格式](../../../sdk/editing.zh.md) 读取二进制段，每个方向至多 16 MiB。通过认证并收齐消息后才调用编辑器。丢弃无 ID 的通知，拒绝批量请求。编辑线程非阻塞轮询，限制连接数和空闲时间。

端点默认关闭。桌面只服务当前焦点镜头。无界面宿主操作启动时指定的工程。Python 可直接使用同一协议。原生插件通过宿主表调用相同方法。对端协议不同时通过适配器转换。

## 验收

准备 15 个不同任务、一处重复出现的 A3 和两名人员。一次分配整段，在 STAR 按负责人筛选，重新分配其中一张并取消另一张的分配。通过原生控件勾选再取消 A3，核对两次同步、统计和防回传。保留 ID 修改 A3 编号，重新加载匹配时序。先并发修改负责人和完成状态，再并发设置不同负责人。断开期间发布修改，按游标补齐，日志溢出后用整份快照恢复。测试后台镜头、过期文件、已删除人员、负责人和完成状态混合批次含无效任务和文件写完后的失败。还需覆盖 ABI 2 订阅者、失败回执、原生草稿冲突、不同字段的原生编辑和两个客户端共用请求键。在实际连接 Richard 的应用前，先用回环客户端检验相同的宿主契约。
