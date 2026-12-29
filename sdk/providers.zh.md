# 实现 STAR 扩展

[English](providers.md) · [构建](README.zh.md) · [编辑器方法](operations.zh.md) · [远程画卡](remote.zh.md)

扩展接收 `invoke` 调用，参数为 `params:{id,kind,input,settings?}`。[声明设置页](settings.zh.md)的模块每次调用都会收到自身的 `settings.values`。后台任务和媒体流使用启动时的快照。返回一个对象，二进制方法另带一段字节。C++17 适配器 [star_provider.hpp](include/retas/star_provider.hpp) 用 `const star_host_v2&` 构造扩展实例，并调用其 `star::Result invoke(star::Packet)` 方法。适配器复制输入、捕获异常，并在卸载时释放实例。[摄影表检查器](examples/sheet.cpp)提供完整实现。

本页每个客户端请求都要在顶层传入 `session`。选择扩展时还要在顶层提供 `plugin,id,version`，三个字段共同标识一个接口。通过 `extensions.list` 发现可用项。客户端取得相应权限后可直接调用公开项，编辑器可通过声明的 UI 调用私有项。版本不符返回状态 7。目标、输入或本次启用失效时，应丢弃旧结果并重新读取。

## 检查与编辑时序

申请 `timeline.read`，从 `project.get` 获取 `timeline,timingRevision,bank,track,frame,frames`。发送请求时将 `timingRevision` 作为 `revision`。从零计的 `first` 指定窗口起点，`count` 为 1 到 512 格。`timeline.get` 返回原始标记、标签和解析后的画张 ID。标记 0 为延续，1 为画张，2 为中间张，4 为反向，8 为显式空格。多个延续格可引用同一张画。

`timeline.media {first,count}` 返回当前页的媒体轨、摄影表音频是否存在、演出说明、对白及覆盖查询区间的摄影批注。轨道起点和裁剪位置使用工程帧，`soundStart` 默认取轨道起点。源长度和可选时长用秒表示。批注保留原始起止帧，反向箭头也保留方向。播放文件路径留在编辑器内。

调用 `timeline.preview` 时传入扩展标识和 `timeline,revision,bank,track,first,count,options?`。扩展收到窗口、轨道和时序信息及 `options`，提示扩展还会收到 `media`。返回结果包含 `kind,timeline,revision,preview`。工作台的摄影表菜单显示播放头附近的结果，可以点选行跳转或执行播放列表。关闭或停用扩展会清除预览。修改实际曝光需要单独提交编辑。

| 类型 | 回调返回值 |
| --- | --- |
| `column,track,review,cue` | `{markers:[{frame,last?,label,rgba?}]}`，最多 2048 条，每个标签最多 256 个 UTF-8 字节。结束帧包含在区间内。颜色为无符号 RRGGBBAA 整数。 |
| `playback` | `{frames:[...]}`，包含 1 到 4096 个窗口内的帧号，允许重复。 |
| `interpolation` | `{values:[...]}`，按帧升序为每格返回一个有限数值。 |
| `onion` | `{references:[{frame,opacity}]}`，最多 32 个不同的可解析帧，透明度范围 0 到 1。 |
| `inbetween` | `{proposals:[{frame,drawing}]}`，目标帧互不重复，画张 ID 必须出现在当前窗口。 |

以下 Python 示例使用演示宿主，启用 `studio.sample.sheet`，客户端取得 `timeline.read` 权限。宿主与客户端共用[启动指南](README.zh.md)中的监听设置。

```python
from star_sdk import Client

star = Client(41972, "demo.sheet")
ctx = star.context()
page = star.request("timeline.preview", plugin="studio.sample.sheet", id="holds",
                    version=1, bank="derived", track=0, first=0, count=12,
                    timeline=ctx["timeline"], revision=ctx["timingRevision"])
print(page["preview"]["markers"])
```

实际编辑前，向 `timeline.plan` 传入 `timeline,revision,bank,op,origin`，每个位置为 `[track,frame]`。执行 `move` 或 `copy` 时提供 `target`，也可用 `cells` 指定最多 512 个选中位置。执行 `resize` 时将 `edge` 设为 `first` 或 `last`，并提供新边界 `frame`。STAR 将延续格扩展为完整曝光段，返回 `spans,overwrite`。用原始请求参数调用 `timeline.move`，需要 `timeline.write`。宿主会重新计算移动方案。确认目标重叠可以接受后再传入 `replace:true`。

复制和跨轨移动还需要 `document.read,document.write`。影响画张目录的撤销、重做也需要这两项权限。通过 `timeline.newDrawing {timeline,revision,bank,track,frame,number,vector}` 在空曝光上创建原生画张并切换到该张，需要文档和时序的读写权限。通过 `project.drawings {offset?,limit?,revision?}` 和 `document.read` 枚举画张目录，翻页时沿用目录修订号。`Client.drawings()` 自动处理分页。

## 生成图像

客户端使用 `jobs,filters,document.read` 调用 `image.start`，提供扩展标识、原始 `target` 和 `x,y,width,height`。可选字段为 `surface,parameters,inputs`。默认读取当前 RGBA8 平面。渲染器默认使用 `composite`，按画纸坐标取得可见图层合成结果，其中包含矢量墨线，排除纸张背景。宿主在新建的辅助进程里运行算子，计算期间无法回调编辑器。

工作进程接收 `x,y,width,height,format,surface,parameters,sources`。`sources` 中的描述项用 `offset,bytes,width,height,surface` 标明共享输入中的区域。图块均为紧密排列的非预乘 RGBA8。生成器的输入字节数为零。混合算子要求两个同尺寸图块。工作台选择同轨上最近的一张不同前画，跳过延续格和空格。客户端可以在 `inputs` 中按 `document.capture` 的请求格式另选输入帧，需额外申请 `timeline.read`。

返回 `{format:"rgba8"}` 及每像素四字节的完整输出。宿主还会核对可选的 `width,height,stride,bytes`。输入总量和结果各有 16 MiB 上限，大图请分区处理。

1. 保留收到的 `job`，轮询 `job.poll {job}`，直到状态离开 `running`。JSON 客户端传入 `metadataOnly:true`。原生调用方可用返回的像素预览。
2. 状态为 `complete` 后，可使用 `document.write` 调用 `image.apply {job}`，或用 `job.release {job}` 释放。应用时宿主重新核验每个来源，采用保存的像素、区域和目标。成功应用会释放任务。合成预览只能写入可接受像素编辑的绘画平面。
3. 用 `job.cancel` 取消运行中的任务。取消、失败和放弃的结果都需要释放。每个镜头最多保留四个任务，300 秒未访问后过期。切换当前镜头会丢弃工作台的滤镜预览。

## 图像解码和流媒体

`file.probe` 将文件的前 4096 字节以内、`operation:"probe"`、总文件长度和 `options` 发给指定格式、编解码器或封装扩展。返回 0 到 1 的 `confidence`。`file.thumbnail` 向缩略图扩展传递文件字节和 `operation:"thumbnail",maxWidth,maxHeight,options`。输入文件上限为 16 MiB，每边上限可设为 1 到 2048 像素。返回 `width,height,format` 及符合边界的紧密排列 RGBA8 图像。JSON 客户端使用 `metadataOnly:true`。两个方法都接收 `path`，需要 `formats,file.read`。`file.export` 可通过 `surface:"composite"` 导出合成画面。

流式处理需要在 `codec` 或 `container` 上设置 `stream:true`。[流媒体示例](examples/media.cpp)支持标准 PCM16 WAV 和 SRV1。后者是无损序列，四字节签名之后依次为小端 32 位宽、高、整数帧率与连续的 RGBA8 帧。WAV 示例只接收基础的 44 字节文件头。两个示例都要求时间戳从零开始且连续。

### 客户端调用顺序

`stream.open` 接收扩展标识、`mode,path,options?`，编码时还需提供 `spec`。结果为 `stream,spec`。每条流独占辅助进程、文件和扩展内部句柄。后续操作均传入 `stream`，沿用相同调用者和会话。全程需要 `formats`，`decode` 另需 `file.read`，`encode` 另需 `file.write`。

| 媒体 | 参数和时间单位 |
| --- | --- |
| `video` | `{media:"video",format:"rgba8",width,height,rate}`。每包一帧，速率以帧每秒计。 |
| `audio` | `{media:"audio",format:"pcm_s16le",channels,rate}`。交错排列的有符号小端 16 位采样。速率为每声道每秒采样数。 |

- `stream.write {stream,pts,samples}` 接收一包原始数据。时间戳为非负整数，后一包起点必须大于或等于前一包终点。视频传 `samples:1`。也可让宿主提供像素，传 `target` 并申请文档读取权限，或传 `source:{timeline,revision,bank,track,frame}` 并申请文档和时序读取权限。默认读取合成画面。`onBlank:"transparent"` 将空曝光转为透明帧，无法解析的画号仍会失败。关闭流时 STAR 再次核对时序和画张代次。
- `stream.read {stream}` 的 `state` 为 `more`、`packet` 或 `end`。完整包还包括 `pts,samples,bytes`。使用原生 ABI 或[回环二进制消息](editing.zh.md#传输二进制数据和订阅变更)可传 `binary:true`。纯 JSON 请求会在消耗下一包前拒绝此选项。`stream.apply {stream,pts,target}` 需要文档读写权限，将最近解码的视频帧写入已核验绘画平面的左上角。
- `stream.close` 通知编解码器收尾，STAR 关闭暂存文件后以独占创建方式发布非空结果。其他程序抢先创建的同名文件会保留。`stream.cancel` 放弃该流。关闭或取消均使句柄失效。处理过程中的编码错误、卸载和 300 秒空闲也可能使句柄失效。每个镜头最多同时打开四条流，每包上限为 16 MiB。

在演示宿主中用 `--plugin-grants formats,ui` 启用 `studio.sample.media`。授予客户端 `formats,file.write,document.read,timeline.read`，使用尚未占用的绝对路径。WAV 设置页可选择下一次解码时每个包每声道读取 1024、2048 或 4096 个采样。宿主和客户端可以位于不同工作目录。

```python
from pathlib import Path
from star_sdk import Client

star = Client(41972, "demo.frames")
encoder = dict(plugin="studio.sample.media", id="frames", version=1)
print(star.export_frames(encoder, str(Path("cut.srv").resolve()), range(12)))
```

### 编解码器回调

宿主打开文件后发送 `operation:"open"` 和 `mode,options`。编码器还会收到 `spec`，返回 `{handle}` 及可选的文件头字节。解码器收到 `size` 与最多 4096 字节的探测数据，返回 `{handle,spec,consumed,want}`。已消耗字节数为文件头长度，下次请求的块长为 1 字节到 16 MiB。扩展内部句柄使用私有标识。

每次 `write` 接收句柄、`pts,samples` 和原始数据，返回空对象及本次产生的编码字节。每次 `read` 接收句柄、最多为请求长度的字节和 `eof`。回调需消费整块，返回 `{state:"packet",pts,samples,want}` 和完整原始数据包，或返回 `{state:"more",want}` 且不带字节。到达文件尾且输入为空时返回 `{state:"end"}`。末包残缺时应报错。`close` 回调可追加尾部或通过 `replaceHeader:true` 返回与原文件头等长的替换数据。即使未收到关闭请求，也要在模块卸载时释放全部资源。

## 服务、资源和审片

在 `requires` 中声明服务的精确版本。先启用[画稿实验室](examples/workbench.cpp)，再启用[审片示例](examples/pipeline.cpp)。后者依赖统计服务，缺少可选归档服务时仍可运行。`services.call` 接收扩展标识和 `input`。启用时检查必需依赖。依赖卸载后，对它的调用返回不可用。重入或循环调用返回忙碌。

| 需要 `services` 的方法 | 扩展接口 |
| --- | --- |
| `resources.list` | 输入 `operation:"list",query,limit,cursor?,revision?`。返回 `items,revision,next`。每页最多 128 条，每条为 `{key,title,mediaType,bytes}`。下一页沿用相同查询、修订和收到的游标。空游标表示结束。 |
| `resources.read` | 输入 `operation:"read",key,revision`。返回 `item,revision` 和长度一致的资源字节。JSON 客户端可以用 `metadataOnly:true` 仅请求元数据。 |
| `checks.run` | 输入 `context,options`。返回最多 1024 条 `findings`，每条有 `code,severity,message`。级别为 `info,warning,error`。可选 `drawing` 或 `cell:{bank,track,frame}` 必须在有效权限内可见。 |
| `workflow.plan` | 输入 `context,options`，还需要 `commands`。返回最多 256 条 `steps`，格式与 `actions.run` 相同。宿主校验各命令标识及参数。客户端可检查方案后再运行。 |

检查和工作流只能使用调用方与扩展共有的读取权限，准备结果时禁止执行命令。之后通过 `actions.run` 执行时以调用者当前权限为准。若某一步失败，先前成功的操作仍然生效。
