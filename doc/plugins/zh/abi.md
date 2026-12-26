# 原生 ABI 与请求分派

[English](../abi.md) · [架构](README.md) · [编辑器操作](editor.md)

## 函数表

ABI 2 头文件为 `<retas/star.h>`。下列声明沿用 `<retas/plugin.h>` 中的导出和调用约定宏。入口采用 C 链接。

```c
typedef struct star_packet_v2 {
    const char *json;
    uint32_t length;
    const uint8_t *data;
    uint32_t bytes;
} star_packet_v2;
typedef int32_t (RETAS_CALL *star_reply_v2)(void *, const star_packet_v2 *);
typedef int32_t (RETAS_CALL *star_call_v2)(void *, const star_packet_v2 *,
                                            star_reply_v2, void *);
typedef struct star_host_v2 {
    uint32_t size, abi, capabilities;
    void *user;
    star_call_v2 call;
} star_host_v2;
typedef struct star_plugin_v2 {
    uint32_t size, abi;
    void *user;
    star_call_v2 invoke;
    void (RETAS_CALL *shutdown)(void *);
} star_plugin_v2;
RETAS_EXPORT int32_t RETAS_CALL
star_plugin_load_v2(const star_host_v2 *host, star_plugin_v2 *result);
```

使用目标平台默认对齐方式和与宿主相同的架构。读取字段前检查 ABI 2 和两张表的大小。调用者填写结果表容量，模块填写支持的前缀并返回 `RETAS_OK`。新增字段只追加到末尾。宿主表可保留到关闭回调结束。加载失败由模块自行清理。协商成功后，宿主在卸载库前调用一次关闭回调。返回前应停止线程，解除外部回调。

接收方只在本次调用期间借用消息。JSON 是严格的 UTF-8 对象，长度为 1 到 1,048,576 字节，不含 C 终止符。二进制数据为 0 到 16,777,216 字节。长度非零时指针必须有效。拒绝重复键、容器嵌套超过 32 层、非法 UTF-8、非有限数、整数溢出和越界坐标。乘法和内存分配前先检查大小。ID、路径和显示文字不得包含内嵌 NUL。

向宿主发送 `{"method":"project.get","params":{}}`。插件接收形如 `{"method":"invoke","params":{"id":"ink","kind":"output","input":{}}}` 的请求。响应直接包含结果对象和可选数据。成功时在返回前恰好调用一次响应接收器，接收失败时向上传递状态。操作失败可返回一个含 `message` 和 `details` 的诊断对象并返回状态码。在接收器中复制借用数据。各回调捕获自己的 C++ 异常。成功响应缺失、格式错误或多次响应都视为失败。

| 状态 | 含义与处理 |
| --- | --- |
| 0 `RETAS_OK` | 使用响应。异步写入被接受后仍要查询终态。 |
| 1 `RETAS_INVALID` | 修正参数或清单。 |
| 2 `RETAS_DENIED` | 检查权限、回调阶段、锁和目标。 |
| 3 `RETAS_STALE` | 丢弃旧目标或游标，重新查询。 |
| 4 `RETAS_FAILED` | 读取诊断，重试前先核对是否已发布。 |
| 5 `STAR_CONFLICT` | 对比冲突字段或重新读取变化的文件。 |
| 6 `STAR_BUSY` | 等待当前操作结束，再重新校验。 |
| 7 `STAR_UNSUPPORTED` | 查询能力或选用支持的数据表示。 |
| 8 `STAR_CANCELLED` | 释放草稿和待处理界面。 |
| 9 `STAR_LIMIT` | 缩小分页、矩形、嵌套或任务数。 |

## 发现与启用

```json
{
  "abi": 2,
  "id": "studio.ink",
  "title": "Ink tools",
  "version": 1,
  "library": "ink.dll",
  "capabilities": ["ui", "commands", "document.read", "document.write", "tools"],
  "contributes": [
    {"id":"ink","kind":"output","title":"Ink","version":1},
    {"id":"check","kind":"command","title":"Inspect ink","version":1},
    {"id":"inspect","kind":"button","title":"Inspect","slot":"star.panel.layers.footer","command":"check"}
  ]
}
```

扫描选定目录本层的 `*.retas-plugin.json`。动态库必须是同目录的普通文件，启用时再次检查路径。ID 为 1 到 128 个 ASCII 字母、数字、点、下划线或连字符。目录以 `(plugin,id)` 为键，同一插件内各扩展项 ID 唯一。版本为正整数，默认 1。可选 `requires` 数组包含服务依赖 `{plugin,id,version,optional}`。除可选项外，指定服务必须已启用且接口版本完全一致。由用户决定启用和信任。服务卸载后调用暂时不可用，直到服务恢复。调用时拒绝循环。

`command` 可以用 `requiresGrants` 声明模块权限的一个子集。发现和执行命令时，宿主要求调用者在 `commands` 之外还持有这组权限。动作、通过服务间接执行的命令和直接调用都要做相同检查。例如，远程绑定命令即使只通过编辑器读取文档，也可要求文件写权限。

启用模块前展示所有申请权限。只保存模块 ID 的旧设置不能授予 ABI 2 权限。需要明确授权或另行配置覆盖全部当前权限的允许列表，包括命令行启用和恢复偏好时。测试模块新增写权限后恢复旧设置。

整份目录校验通过后再替换。扫描失败保留原模块。启用时子进程对照父进程定义检查清单。扩展项和权限最终由父进程决定。握手成功才发布，在禁用、重扫或检测到断连后撤下。激活期间拒绝管理操作。每次激活具有独立身份，避免旧结果落到重载的实例。

| 权限 | 用途 |
| --- | --- |
| `ui`、`ui.override` | 添加界面或替换允许的原生区域。替换同时需要两项。 |
| `commands`、`draw`、`tools` | 注册或执行允许的命令、旧版钢笔回调、工具处理阶段。 |
| `document.read`、`document.write` | 读取画稿或提交经过校验的画张编辑。 |
| `timeline.read`、`timeline.write` | 查询时序或修改实际曝光、摄像机和参考图。 |
| `production.read`、`production.write` | 读取任务或修改 ATS。写入同时需要两项。 |
| `events`、`services`、`storage` | 读取授权事件、调用服务或访问私有数据。 |
| `filters`、`formats`、`jobs` | 提供计算、格式处理，启动和收取独立任务。 |
| `file.read`、`file.write` | 请求宿主导入文件或导出新文件。指定路径需要对应权限。 |

权限仅限制通过 STAR 发起的调用。原生库直接访问设备、GPU、进程和网络时使用自身的系统身份。宿主能管理生命周期时再提供相应适配器。公开接口使用数据消息传递输入和输出。

## 执行、服务和任务

`system.describe {}` 返回 ABI、权限、方法、上限和可用位置。`extensions.list {kind?}` 返回已启用的扩展描述。`extensions.invoke {plugin,id,version,input}` 调用匹配的提供方。调用者需要对应权限，调用服务还需要 `services`。客户端或其他模块直接调用的项目须显式声明 `"public":true`。拒绝直接调用界面控件和事件。只有宿主能发起生命周期、输入捕获、通知和界面事件。公开工具阶段可以处理调用者给出的数据，无权向正在进行的手势注入输入。

每次访问宿主都取当前激活权限、发起者有效权限和回调阶段允许权限的交集。命令、动作、服务调用链和任务逐层传递交集。按模块调用栈确定执行身份，忽略载荷中的身份声明。用户直接操作时从所选模块权限开始。只读客户端不能通过权限更大的模块写入。加载、关闭和独立计算任务的阶段权限为空。事件和纯计算回调只可执行只读查询或本地计算。父进程执行这些校验，包括远程回调。所属线程最多允许八层跨模块调用。拒绝自身重入、循环、嵌套管理、外部线程调用和回调外访问。

每个子进程使用 [bridge.cpp](../../../src/studio/plugins/bridge.cpp) 中的私有通道，帧有大小上限，二进制载荷单独传递。断连后只移除受影响模块，已完成的请求仍生效。宿主不隐式重试。受信任的回调直接在所属线程运行，交互处理要短。计算任务将独立数据交给全新子进程并禁用对宿主的调用，可在无界面环境执行。

同步工具、自定义控件、叠加层和光标的辅助进程时限为 400 毫秒，其他同步调用和加载为十秒。时限用于处理卡住的子进程，宿主已经开始的编辑器操作可能持续更久。连接断开后，先移除当前激活实例，再通知界面。中止其手势并将取消通知送给仍在运行的阶段。每条流在整个生命周期内独占一个辅助进程，每个图像任务各用一个新的可取消进程。

| 方法 | 参数 | 结果 |
| --- | --- | --- |
| `job.start` | `plugin,id,version,input` 和可选二进制输入 | 调用者及会话范围内的 `{job}` |
| `job.poll` | `job` | `{state:"running"}` 或终态 `{state,status,result}` 和输出数据 |
| `job.cancel` | `job` | 取消终态或已经完成的状态 |
| `job.release` | `job` | 终态后返回 `{}` |

每个会话最多四个任务，含保留的结果。所有者 300 秒未轮询时取消遗留任务并释放结果，后续访问返回过期。销毁时先取消并等待任务结束，再释放通道。已取消的结果不能发布。调用者提交编辑时仍须携带原有前置条件。子进程中忽略取消的任务必须能被终止。I/O 线程等待时，任务所有者应能独立终止子进程。取消任务时强制结束子进程，回收后才销毁进程状态。进程内同步故障无法保证恢复。

## 订阅

声明 `{kind:"event",id,title,topic}`，主题可为 `production.changed`、`production.receipt`、`document.changed`、`timeline.changed`、`project.focus` 或 `job.finished`。所属线程在操作结束后观察提交的修订并记录事件，包括原生编辑和撤销。文档和时间轴快照附带游标。合并的变化带重置标记。在后续所属线程调度中、发起调用栈之外投递匹配记录。检查事件和领域权限。回调从 `input` 收到日志载荷，返回 `{}`。自动投递时抑制自己发起的变更，轮询仍可读取。

原生的 `document.checkpoint` 订阅需要 `events` 和 `document.read`，通过独立于重放日志的保存回调投递。发起保存时，编辑器同步发送 `phase:"begin"`，其中包含检查点 ID、会话、画张、代次和游标。返回前应将请求绑定到这些值。STAR 异步编码已冻结的 Spider 快照，按序投递 `phase:"chunk"`，每次附带 `offset,size,final` 和最多 1 MiB 字节。编码失败时携带 `error`。只有各偏移连续且最终长度符合声明，才能接收为完整快照。中断的投递不构成完整检查点。详见[插件接口](../../../sdk/operations.zh.md)和[参考发件目录](../../../sdk/remote.zh.md)。

投递权限以上次发起时的有效权限为上限。测试无后续交互时完成、事件丢失后重新取快照以及投递前卸载。任务和制作终态回执（含失败）仅投递给已订阅的原发起实例。后台镜头完成的结果保留在原镜头，等待重新聚焦。会话销毁或激活实例替换后放弃投递。私有回执只供所有者查询。通知回调只读。后续写入或显式收取任务在新的用户命令调用中进行。宿主不把通知结果直接转成编辑。

## 语言与工具边界

C ABI 独立于编辑器头文件。提供拥有响应副本的 C++ 包装、使用外部协议的 Python 客户端和独立可安装的 CMake 目标。Rust 可以绑定 C 布局。Lua 与 JavaScript 可适配相同消息。语言绑定须保留 64 位身份，区分 null 与缺省字段。开发工具包括清单检查、示例模块、目录查询、事件监听与命令行执行。通过成功重扫和显式启用重载。
