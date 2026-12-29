# 编辑 STAR 镜头

[English](editing.md) · [请求协议](operations.zh.md) · [高级摄影表](advanced-time-sheet/README.zh.md)

先查询 `system.describe`。它按调用方授权和当前宿主列出可用方法。对象 `methodGrants` 列出各可用方法的基础权限。具体命令、文件操作和部分参数还会单独校验。插件的 `star_host_v2::call` 与本地 [Python 客户端](python/star_sdk.py) 使用相同方法名。每次访问镜头都要带上 `project.get` 返回的 `session`。除特别说明外，序号从 0 开始。参数后的 `?` 表示可选。

## 选择读写依据

| 编辑对象 | 先读取 | 写入时携带 |
| --- | --- | --- |
| 当前画稿 | `document.get` | 完整的 `target`，包括视图和蒙版版本 |
| 律表、胶片、媒体、纸张 | `project.get` | `timeline` 和由 `timingRevision` 取得的 `revision`。Python 的 `at_time(method, snapshot, **args)` 可自动填写 |
| 摄影台 | `stage.get` | 返回的 `revision` |
| 透光台 | `light.list` | 返回的 `revision`，可附 `owner` 校验当前画张 |
| 制作管理 | `production.get` | `project`、唯一 `request` 和相应的版本或字段前置条件 |
| 工作台 | `project.get` | `navigationRevision` 和下文各方法要求的版本 |

切换当前画张、撤销、切换时间轴或收到状态码 3 后，应重新读取。画张 ID 对应本镜头内的图像，登记号定位它的一次摆放，ATS 任务键在重复曝光和改号后仍指向同一任务。不要用列表行号或画张编号代替这些 ID。分页时沿用首次读取的版本，按 `next` 继续读取，直到它为 null。

## 保持当前画布不动，预先准备透光台

查询需要 `timeline.read`，修改还需要 `timeline.write`。下面的演示工程示例还用 `document.read` 解析画张 ID。

在终端设置共享的 `STAR_SDK_TOKEN`，按[启动说明](README.zh.md)准备 Python 路径，并使用 `star_sdk_host --demo --sdk-port 41972 --sdk-grants document.read,timeline.read,timeline.write` 启动示例宿主。

```python
from star_sdk import Client

star = Client(41972, "inbetween")
star.context()
ids = {int(r["number"]): r["drawing"] for r in star.drawings() if r["track"] == "A"}
table = star.lights()
star.edit_lights(table, [
    dict(op="add", table=ids[n], scope="drawing", drawing=ids[source], set=dict(opacity=50))
    for n in (2, 3, 4) for source in (n - 1, 5)
])
print(star.lights(drawing=ids[3])["references"])
```

在新的演示镜头中，先按上例创建客户端、读取画张 ID，再将批量添加改为下面的实时跟踪事务。每次切换画张，都在本张透光台加入前一张和 A5。连续曝光不重复计数。

```python
star.edit_lights(star.lights(), [
    dict(op="follow", slot="before", mode="relative", offset=-1, set=dict(opacity=30)),
    dict(op="follow", slot="after", mode="fixed", drawing=ids[5], set=dict(opacity=50))
])
```

### 登记和跟踪

`light.get` 与 `light.list` 接受 `table?,owner?,scope?,offset?,limit?,revision?`。`table` 默认为当前画张。即使 `table` 指向其他画张，`owner` 仍校验当前画布，空曝光用 0。两个范围都按面板顺序返回，包含隐藏行，每页最多 1024 行。`drawing` 表示指定画张的本张透光台，`shared` 表示镜头通用透光台。结果包括 `working`、显示设置、`references`、调用方自己的 `follows`、`revision`、`total`、`next` 和 `cursor`。

`light.batch {revision,owner?,table?,operations}` 按顺序执行 1–256 项操作。任一项失败，本次请求涉及的登记、顺序、样式、作画张设置和跟踪规则一起回滚。每项操作可以另行指定 `table`。响应描述外层请求指向的表。单项操作可省略 `op`，直接调用 `light.add`、`light.update`、`light.replace`、`light.move`、`light.remove`、`light.set`、`light.clear`、`light.restore`、`light.follow` 或 `light.align`。

| 操作 | 参数与行为 |
| --- | --- |
| `add` | `drawing,scope,set?,gap?,above?`。本张透光台不能引用自己。 |
| `update` | `scope,drawing,registration,set`。只改指定属性。 |
| `replace` | 上述三个标识加 `replacement`。保留登记号和姿态。新画张应在同一轨道和原动画栏，且未固定为外部副本。 |
| `move` | 三个标识加 `to,gap,above?`。按移除前的列表计算插入位置。插入点紧邻作画张时，`above:true` 表示放在作画张上方。 |
| `remove` | 只传三个标识。同一画张的其他登记保留。 |
| `clear`、`restore` | 指定 `scope` 清空一组。在当前画张省略该参数会清空两组，包括隐藏行。`all:true` 清空全部透光台。只有 `canRestore` 为真时才能恢复这次全清。 |
| `set` | 修改 `working:{above,opacity,visible,half}`。当前表还可修改 `opacity,hidden,showAll,onion,colorOnion,earlier,later,steps,followOriginal,originalOpacity`。洋葱皮步数使用不重复的非零有符号整数。 |
| `follow` | 在当前画张声明 `slot,mode,scope?,set?`。默认范围为 `drawing`。 |
| `align` | `pair,fraction,points?`。可先用 `light.alignment` 预览。 |

单行 `set` 支持 `opacity`（0–100）、`visible`、`flipX`、`flipY`、`mode`（`color`、`monotone` 或 `halftone`）、`tint`（RGB24）、`multiply`（布尔值，null 跟随默认设置）、`pose:[a,b,x,y]` 和 `warp`（行优先的九个系数）。姿态将经过投影的点 `(u,v)` 映射到 `(a*u-b*v+x,b*u+a*v+y)`。两个变换都必须可逆。`light.page {table,registration?,opacity?,revision?,offset?,limit?}` 返回翻页时到起始画纸的变换，以及当前作画张坐标下参与合成的参考张。

`light.import {revision,table?,owner?,scope,path,gap?,opacity?,above?}` 另需 `file.read`，将外部图像解码成固定副本，返回 `drawing` 和 `registration`。导入单独执行。

跟踪槽归属于调用方和本次插件激活。`fixed` 使用 `drawing`，`relative` 使用有符号 `offset` 和可选 `bank,track`，`original` 按可选 `track` 跟踪对应原画。明确指定栏或轨道时可以使用零偏移。在未绑定视图中，未指定轨道或栏的相对跟踪按相邻画张取图。端点缺失、引用自身或同组已存在相同参考张时，不新增登记。可传入 `scope,drawing,registration` 显式绑定已有行。规则不会接管无关的手动登记。`mode:"off"` 停止跟踪，加 `removeGenerated:true` 则同时移除该规则生成且仍受其管理的登记。变更范围前应先停止。停用插件或关闭镜头后规则失效，登记数据随原生保存机制处理。

对位传入两条有顺序的 `{scope,drawing,registration}` 和 0 到 1 的 `fraction`。省略标记点时，STAR 以纸心为原点，在统一物理单位下使用两张最终的摆放位置。两张共同的位移、旋转和等比缩放会抵消。旋转沿较短圆弧分配，倍率按几何级数变化，同时旋转和缩放时沿对数螺线运动。传入 `points:[[x0,y0],[x1,y1],[x2,y2],[x3,y3]]` 可按相同顺序在两张原图上各指定两个不同的像素坐标。预览返回两张的姿态，保持镜头内容不变。应用时带上预览版本。

## 编辑画稿

查询需要 `document.read`，写入还需 `document.write`。除特别说明外，以下方法都要携带当前 `target`。组、图层、平面均使用 `document.get` 给出的稳定 ID。下一次写入前使用响应中的新目标。打开模态窗口、手势尚未落定、上层结构受保护或格式不支持，都可能阻止修改。

| 方法 | 除目标外的参数 |
| --- | --- |
| `document.families` | 读取当前文档和图层允许创建或转换的类型码 `layers,planes,convertLayers,convertPlanes`。 |
| `document.layer` | `op:"create"` 使用 `name,family?,gap?,depth?,color?`。`convert` 使用 `family,name?,keep?,depth?`。还支持 `mergeSame,mergeDown,transferDown,mask.apply,monochrome.toggle`。`tone` 接受 `set:{enabled?,shape?,source?,frequency?,density?,degrees?,offset?}`。 |
| `document.plane` | 创建时传 `name,family,color?,gap?`。`rename,color,visible,opacity,label` 传 `value`。`move,duplicate` 传 `gap` 和可选目标图层 ID `destination`。另有 `delete,mergeDown,mergeSame,convert`。 |
| `document.group` | `create` 传 `name,parent?,empty?`。已有组传 `id`。`move,duplicate` 另传 `parent,gap`。`ungroup` 解组。`rename,opacity,blend,label,visible,mask.enabled,mask.inverted` 另传 `value`。根级的 `parent` 为 0。 |
| `document.protect` | 另需 `protection`。传 `kind`（`layer,plane,group`）、`locked`，组操作另传 `group` ID。不能从子项解除上层锁定。 |
| `document.guides`、`document.guide` | 查询辅助线和网格。`add` 使用 `vertical,position`，`move` 使用 `index,position`，`remove` 使用 `index`。`grid` 接受 `spacingMm,subdivisions,origin:[x,y]`。 |
| `document.canvas` | `flipX,flipY,rotateLeft,rotateRight` 作用于整张纸。`trim,fitCamera,resize,resolution` 可能清空历史，必须传 `discardHistory:true`。后两项需要 `width,height`。调整尺寸可传 `anchor`（1–9）或 `offset:[x,y]`。分辨率操作另传 `dpi,resample`。 |
| `document.transform` | `matrix` 为文档像素坐标下的行优先 3×3 变换矩阵。默认变换选区，`whole:true` 作用于全图。`planes:[[layer,plane],…]` 可以指定多个平面。`duplicate:true` 保留原内容。可用 `label` 指定撤销项名称。 |
| `document.clipboardInfo`、`document.clipboard` | 查询无需目标。私有剪贴板按调用方和镜头隔离。`copy,cut,clear` 接受 `scope` 为 `plane` 或 `layer`。另有 `paste,pasteHere,convertPaste,release`，转换粘贴接受 `family,layer`。系统剪贴板命令另需授权。 |

### 特殊平面内容

用 `document.content` 读取，通过 `document.setContent` 传入 `kind` 和修改字段。画框与消失点操作作用于当前平面。未知内容保持封装。画框 `position`、文字 `anchor` 都使用一对整数像素坐标。

- `frame` 接受 `position`。摄影画框还可修改百分比 `scale` 和角度 `angle`。也可单独传 `preset`，0–4 分别表示左上、左下、中心、右上、右下。
- `perspective` 接受 `angleStep`（1、5、10、15 或 30）、`color,opacity` 和最多十个 `points:[{position,selected?}]`。
- `text` 的 `op` 为 `create,append,indication,update,bake`。新建时提供 `text`。可选字段有 `font,size,color,anchor,line,lineAnchor,lineColor,width,height,reading,style,arc`。文字和连线颜色按原生 COLORREF 顺序排列。查询 `style` 获取可用排字属性。`arc` 可以置为 null 或提供 `radius,start,sweep,inward,justify`。`bake` 将文字绘入当前光栅，其余操作保留可编辑文字。
- `adjustment` 返回 `name,helper,editable,parameters`。使用 `document.filter` 编辑原生调整平面。

### 选区、笔画与效果

`document.selection` 需要 `op,label`。`ellipse` 和 `box` 传 `center:[x,y],radii:[x,y],angle?`。`mask` 传 `x,y,width,height`，附带按行排列、每像素一个字节的二进制数据。输入蒙版中零表示未选中，非零表示选中。三种操作的 `combine` 取 0–3，依次表示替换、添加、减去、相交。`move` 接受整数 `dx,dy`，`expand,shrink` 接受像素半径 `radius`。`color` 使用 `mode,rgba,additive?,minimumWidth?`。选区图层支持 `fromLayer,toLayer,addLayer,subtractLayer`。通过 `Client.packet` 调用 `document.selectionMask {target,x,y,width,height}` 可读回矩形区域的 `mask8` 覆盖数据。

`document.vector` 接受 `line,label,spans`。以不重复的 `index` 选择 1–4096 个线段。可修改图层像素坐标下的 `start,end,control`，或用 `widths:[[parameter,scale],…]` 指定宽度曲线。坐标舍入到十六分之一像素。共享端点必须给出一致的位置。曲线至少有两个点，参数在 [0,1] 内严格递增，倍率非负。一次最多提交 16,384 个宽度节点。整条线的 `width` 可单独调整。绝对线段编辑不能同时提交 `dx,dy`。

取得 `tools` 后，查询 `tools.list` 和 `tools.describe {recipe,input?,settings?}`。只有报告 `gesture:true` 的预设能脱离编辑器的实时输入运行。描述中包含适用的原生字段名、可用状态和参数值。调用 `document.gesture {target,points,recipe,settings?,parameters?,width?,color?,secondary?,mask?}`。使用内置笔刷时以 `brush` ID 替代 `recipe`。传入 1–8192 个 `[x,y,pressure?]` 点。`document.erase` 接受 `points,width,mode?,pattern?,pressure?`。`document.fill` 接受 `x,y,rgba,gap?,margin?,stopIfLeaked?,separated?`。笔画颜色用原生 64 位打包值，`rgba` 用四个 8 位通道。

取得 `filters` 后，查询 `filters.list`。调用 `document.filter {target,name,parameters,label?,op?}`。默认 `apply` 执行普通滤镜。调整图层上的 `insert` 创建可配置的调整平面，`update` 修改当前调整项的参数。`execute` 和 `accept` 直接执行原生滤镜或接受参数面板的结果，受原生绑定条件限制。

| 滤镜 | 参数 |
| --- | --- |
| `contrast`、`hsv`、`balance` | 依次为 `contrast,brightness`、`hue,saturation,brightness`、`red,green,blue,keepLuminosity?` |
| `level`、`toneCurve` | `channels:[[low,high,gamma,outputLow,outputHigh],…]` 或 `interpolation,curves`。每条曲线为 `[x,y]` 数组 |
| `unsharp`、`gaussian`、`dust` | 依次为 `range,contain,strength`、`pixels,mm?`、`mode,pixels,mm?` |
| `autoContrast,sharpHard,sharpSoft,blurHard,blurSoft` | 空对象 |

`document.edit` 中的 `layer` 操作还可修改 `blend,alphaLocked,reference,draft,clipped,monochrome,tint,label,opacityMode,offset,translate`。`offset:[x,y]` 设置图层的绝对原点，`translate:[dx,dy]` 执行原生相对移动。原生移动可能按完整瓦片扩展光栅并改变存储原点。`effect` 的 `action` 可取 `add,update,move,duplicate,remove`。用 `index` 定位已有节点，移动或复制另传 `to`。添加和更新支持 `name,parameters,enabled,opacity,stops,mask,maskEnabled,maskInverted` 等适用属性。效果不透明度为 0 到 1，渐变色标是 `[position,rgb]` 对。

## 编辑摄影表和摄影台

查询律表需要 `timeline.read`，修改还需 `timeline.write`。`primary` 为原画，`derived` 为动画。沿用原生的整表、轨道和编号保护检查。

| 方法 | 除版本信息外的参数 |
| --- | --- |
| `timeline.sheet`、`timeline.report` | 读取版式、演出指示、可见栏、历史状态或未解析曝光统计。用 `offset,limit` 分页读取缺失画张。 |
| `timeline.mapping`、`timeline.adjacent` | 传 `bank,track,frame`，返回解析结果、显示替代、手动关联、原画和匹配状态。前者附带候选画张，可传 `allTracks`。后者附带前后不同的曝光画张。 |
| `timeline.map` | 用 `bank,track,frame,drawing` 指定画张 ID。传 null 清除关联。 |
| `timeline.writeCells` | `bank,track,frame,columns`。按列提供矩形区域，最多 16,384 格。`mark` 为 0 延续、1 画张、2 中割、4 反向、8 空白。仅 1 需要非空 `label`。 |
| `timeline.transcription`、`timeline.transcribe` | 预览或执行原画转动画，参数为 `track,frame,tracks,frames,order?`。按 `appearance` 或 `keyNumber` 编号。一次预览最多 8192 格。 |
| `timeline.drafts`、`timeline.draft` | 查询全部草稿轨，指定 `track` 可读该轨关键位置。`add` 传 `name`。指定草稿轨后可用 `show` 加 `visible`、`set` 加 `frame,drawing`（null 为空白）、`removeKey` 加 `frame` 或 `remove`。 |
| `timeline.newDraft` | 用 `track,frame,name?` 新建草稿画张，另需画稿读写权限。 |
| `timeline.protect` | 另需 `protection`。传 `locked` 锁定或解锁整表，另传 `bank,track` 则只操作一轨。 |
| `timeline.annotations`、`timeline.annotation` | 读取可传 `offset?,limit?`。`set` 传 `kind,first,last,lane,track?,box?,index?`，文字另传 `text`，箭头可传 `width`。`remove` 传 `index`。`draw,erase` 使用 `mode,width,points`，分别另传 `color` 或 `height`。 |

`timeline.editSheet` 每次指定一种操作。`voice` 使用 `first,values`。`direction` 使用 `text,mode?`。`lane` 使用 `lane,visible`。`rename` 使用 `track,name`。`format` 可修改 `frames,tracks,fps,guide,page,frameDisplay`。`frames.insert` 和 `frames.remove` 使用 `first,count,adjustMotion?`。`track.insert` 使用 `track,name`，`track.remove` 使用 `track`，`track.order` 使用完整排列 `order`。`autoInput` 接受 `bank,track,lastTrack,first,last,start,end,spacing,repeats`。改变表结构时要求未关联制作管理、没有受保护轨道和草稿轨。删除轨道或调整顺序前先处理摄影台上的轨道引用。

`stage.get` 返回节点层级、外观、可见性关键帧和运动通道。`stage.sample {node,frame,camera?,revision?}` 计算指定帧。`stage.edit` 支持 `add,update,move,group,dissolve,remove`。以 `node,set` 修改节点，可选 `name,enabled,width,height,uniform,visible,opacity,tint,mode,eye:{first,end,visible},changes`。`changes` 使用 `[frame,state]` 对替换可见性关键帧。`move` 和 `group` 可传单个 `node` 或多个 `nodes`。`stage.key` 指定 `node,axis`，`op` 为 `base` 时传 `value`，`remove` 时传 `frame`，`set` 时传 `frame,value,interpolation` 和可选的 `incoming,outgoing,left,right`。摄影机保持等比缩放。

## 管理胶片版本、媒体和制作任务

胶片和媒体使用律表的版本和授权。

- `film.get {owner?,frame?,offset?,limit?}` 返回版本和相关画张。`film.track {bank,track}` 返回轨道角色和匹配结果。`film.assignTrack` 在相同地址传 `role:{stage,target?,byNumber?}` 或 null。目标格式为 `{bank,track}`。
- `film.edit` 的 `bind` 接受 `owner,image,stage`。`update` 传 `id` 和 `set:{primary?,complete?,stage?,person?,name?}`，`unbind` 指定 `id`。`film.correction {owner,stage}` 新建修正画张，另需画稿读写。`film.import {owner,stage,path}` 导入图像，另需 `file.read`。`film.display` 传 `track,frame,stage,image,version` 或 `clear:true`。显示替代保留原始律表编号。
- `media.get` 可按 `id` 查询或分页读取。`media.add` 接受 `path,set?,pageOnly?`，`media.relink` 接受 `id,path`。两者都要 `file.read`。桌面宿主会探测源文件，无界面客户端要提供自己探测的 `info:{seconds,width,height,audio}`。`media.update` 传 `id,set`，支持 `name,start,trim,trimFraction,duration,soundStart,visible,muted,opacity,gain,view,rect,transform,embedded,replacesSheetAudio`。`view` 为 `underlay` 或 `subview`，`rect` 为 `[x,y,width,height]`。不透明度和增益取 0 到 1。嵌入另需 `file.read`。`media.protect {id,locked}` 另需 `protection`。`media.remove {id}` 从镜头移除片段。

制作管理使用独立的版本和回执。持有 `production.read` 时，`production.get` 返回来源和原生编号，`production.report {track?,revision?}` 返回工作量汇总、各轨分配统计和可选的转写提示。`production.metadata {request,project,revision,note?,mouth?}` 另需 `production.write`。`mouth` 传入不同轨道的 `{track,enabled}`。使用与[任务分配](operations.zh.md)相同的发布与恢复流程。请求被接受后仍要等待回执确认落盘。

## 查询和交付工程

`project.info` 与 `project.locate {drawing,bank?}` 需要 `document.read`，可查询镜头类型、修改状态、作画时间、画张尺寸、相邻 ID 和固定状态。`timeline.read` 允许查询曝光位置。`file.read` 允许读取可用路径。ATS 路径另需 `production.read`。

- `project.paper` 和 `project.setPaper` 使用律表授权。可修改 `paper:{name?,visible?,opacity?,rgb?,color?}`（不透明度 0–256，颜色为 RGB24 或三个 32 位通道）、动画纸 `frames` 和 `alignment:{light?,image?,video?,track?}`（锚点 0–8）。将纸色或画框设为 null 可移除该项。修改前先读取框尺寸、偏移和边距。
- `project.importSheet {path,bank,table?}` 导入 XDTS 表。`project.importDrawing {path,bank,track,name?,parent?}` 添加未曝光的画张。`project.updatePin {drawing,path?,version?}` 采用现有的可用版本，或提供新版本源文件。后续使用返回的画张 ID。这些方法需要律表写入权限和 `file.read`。后两者另需画稿读写。`project.editPicture {target}` 使用画稿读写权限，将支持的图片转为可编辑状态。
- `project.export {format,path,…}` 需要 `jobs,file.write` 和全新路径。输出 `png,native,spider` 需要画张 `target` 和 `document.read`。输出 `sxf,xdts,clip,cut` 传 `timeline,revision,bank`，需要 `timeline.read`。SXF、CLIP 和镜头交付另需 `file.read`。CLIP 和镜头还需 `document.read`，已关联制作管理时需要 `production.read`。镜头可传 `tracks:[{bank,track}]` 限定胶片范围。插件私有数据仍受归属限制。
- 用 `job.poll` 等待返回的 `job` 完成，再调 `job.release`。Python 的 `finish_export(job)` 处理这两步。等待超时后继续查询同一任务。发布启动后不可取消。导出副本保留工作镜头的保存位置。

## 控制桌面编辑器

`workspace.*` 仅由桌面编辑器提供，均需要 `workspace`。通过 `workspace.get` 查询视图和画色，通过 `project.get` 刷新写入需要的 `navigationRevision`。切换镜头后重新读取。无界面宿主不能绘制面板或操作编辑器。

| 方法 | 控制内容和附加权限 |
| --- | --- |
| `workspace.panels`、`workspace.panel` | 查询原生面板 ID 和实例。传 `id` 和 `op`，操作为 `show,hide,toggle,add`。 |
| `workspace.actions`、`workspace.action` | 需要 `commands`。实时菜单提供可用 `id`、启用状态和额外权限。当前有画张时，写画稿的命令需要 `target`。写律表的命令需要 `timingRevision`。原生保存命令需 `project.save` 和 `file.write`，系统剪贴板命令需 `system.clipboard`。原生界面可能要求选择保存位置。命令分派成功不代表已落盘。 |
| `workspace.view`、`workspace.color` | 前者设置 `zoom,pan:[x,y],angle,flipX,flipY,compact,panelsHidden,reset`，后者设置 `slot,rgb,opacity`。槽位 2 为透明色，不接受 RGB。 |
| `workspace.profile`、`workspace.setProfile` | 查询需 `document.read`，修改另需 `document.write`。`space` 取 `working` 或 `proof` 可读出 ICC 字节。传入对应空间和二进制数据以替换，或用 `clear:true` 复位。可设置 `intent,preview,compensateBlack`。`persist:true` 另需 `project.save,file.write`。 |
| `workspace.tool` | 需要 `tools`。用 `id` 选择可用子工具，可传 `width`。 |
| `workspace.checks` | 需要 `document.read`。传 `target` 和 `layers,groups,planes` 列表。每个平面用 `[layer,plane]` 对表示。空集合清除勾选。 |
| `workspace.pickPlane` | 需要画稿读写和 `timeline.read`。传 `target,x,y`，坐标使用画稿像素。可指定 `scope,diameter,nearest,light`。 |
| `workspace.selection` | 需要 `timeline.read`。传 `selectionRevision,timingRevision`。时间轴传 `cells:[[track,frame],…]`，摄影表传 `rectangle:[firstTrack,firstFrame,lastTrack,lastFrame]`。 |
| `workspace.playback` | 需要 `timeline.read`。`range` 使用 `first,last,loop?`。还支持 `start,pause,stop`、带 `frame` 的 `seek` 和带可选 `byExposure` 的 `next,previous`。 |

## 传输二进制数据和订阅变更

用 `Client.packet` 传输像素、蒙版、画稿快照、ICC 配置、视频帧和音频。返回值是一对 JSON 元数据和原始字节。下面读取可编辑 RGBA8 平面左上角的像素。

```python
doc = star.request("document.get")
header, pixels = star.packet("document.read", target=doc["target"], x=0, y=0, width=1, height=1)
print(header["format"], list(pixels))
```

回环连接在经过认证的 JSON-RPC 头中加入 `params.bytes`，即使输入字节数是零也要写。换行符后紧跟指定数量的原始字节。成功响应的 `result:{json,bytes}` 给出元数据和字节数，换行符后紧跟相应数据。错误响应没有二进制部分。JSON 行上限 1 MiB，二进制每个方向上限 16 MiB。省略 `bytes` 时保持原有纯 JSON 格式。

订阅需要 `events` 和相应读取授权。`timeline.read` 可订阅 `project.navigationChanged,project.selectionChanged,light.changed,film.changed,media.changed,timeline.changed`。`document.read` 可订阅 `project.drawingsChanged,document.changed`。`production.read` 可订阅 `production.changed,production.receipt`。收到重置信号、游标过期或跟踪错误后重新读取受影响状态。按实际事件来源过滤自身修改。宿主事件用于提示重新查询，分页读取快照时保留第一页的游标。
