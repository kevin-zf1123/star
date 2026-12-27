# 远程画卡任务

[English](remote.md) · [启动指南](README.zh.md) · [插件](examples/remote.cpp) · [本地参考端](python/star_remote.py)

STAR 在保存时捕获画张。可选的 `studio.sample.remote` 插件把这次捕获关联到个人分支，写入私有发件目录。本地 Python 参考端把检查点存入 SQLite，只有收到单独的提交请求才推进分支。

```text
保存画张 -> 冻结 Spider 快照 -> checkpoint.json -> sync -> 存储完成
                              commit.json -> sync -> 个人分支头
                                       校验后合并 -> 主线
```

## 运行插件

按[启动指南](README.zh.md)构建示例。使用 Python 3.10 或更高版本，将宿主程序加入 PATH。以下脚本新建私有临时目录，最后一行输出其路径，保留队列和仓库供检查。

```sh
set -eu
export STAR_REMOTE_OUTBOX="$(mktemp -d)"
repo="$STAR_REMOTE_OUTBOX/review.db"
python3 python/star_remote.py "$repo" create A3 C17
star_sdk_host --demo --plugins build/client/providers --enable-plugin studio.sample.remote \
  --plugin-grants ui,commands,document.read,events,file.read,file.write \
  --sdk-grants commands,document.read,file.read,file.write <<'JSON'
{"method":"commands.run","params":{"command":{"plugin":"studio.sample.remote","id":"bind","version":1},"args":{"asset":"A3","branch":"artist","base":"C17"}}}
{"method":"commands.run","params":{"command":{"plugin":"studio.sample.remote","id":"queue","version":1},"args":{}}}
{"method":"commands.run","params":{"command":{"plugin":"studio.sample.remote","id":"commit","version":1},"args":{}}}
JSON
python3 python/star_remote.py "$repo" sync "$STAR_REMOTE_OUTBOX"
python3 python/star_remote.py "$repo" history A3
printf '%s\n' "$STAR_REMOTE_OUTBOX"
```

在同一个终端合并两个修订，并将结果恢复到新文件。

```sh
PYTHONPATH=python python3 - "$repo" "$STAR_REMOTE_OUTBOX/restored.spider" <<'PY'
from contextlib import closing
from pathlib import Path
import sys
from star_remote import Repository

with closing(Repository(Path(sys.argv[1]))) as repo:
    tip = repo.head("A3", "artist")
    assert tip and repo.head("A3") == "C17"
    merged = repo.merge("A3", "artist", "C17", tip)
    row = repo.revision("A3", merged)
    assert (row["parent"], row["other"]) == ("C17", tip)
    repo.restore("A3", row["snapshot"], Path(sys.argv[2]))
PY
```

授予插件 `ui,commands,document.read,events,file.read,file.write`。在 **偏好设置 > 插件 > 远程画卡 > 发件与提交** 选择已有的私有发件目录。留空时使用启动环境中的 `STAR_REMOTE_OUTBOX`。插件在绑定画张时确定目录。要更改后续捕获的去向，请重新绑定。在插件面板选择 **Bind remote asset**，填写资产 ID、个人分支和基点修订。参考仓库中用相同的基点创建资产。绑定按本次启用、镜头和画张区分。用 `unbind` 停止捕获后续保存。已经接收的捕获仍沿用原绑定。

| 操作 | 持久化效果 |
| --- | --- |
| 保存画张 | 发起保存时冻结快照。本地磁盘写入有独立的结果。STAR 先发送开始事件，再按每块最多 1 MiB 传输。插件先发布 `drawing.spider`，再发布 `checkpoint.json`。 |
| `queue` | 无需保存本地文档，立即捕获一份快照。原生数据包上限为 16 MiB，大图使用普通保存。 |
| `commit` | 当前画张仍与最近一次完整保存一致时，排队写入 `commit.json`。开启 **闲置时自动提交** 后，插件到达设定的闲置时长也会排队提交。时长可设为 5 至 300 秒，默认 30 秒。更早的快照继续保留，不用于推进分支。 |
| `status` | 查询当前绑定、本地最新捕获和提交。`receipt` 是本地参考端最近一次确认，同步前为空。 |
| `sync` | 先存完整快照，再按依赖顺序提交。找不到父修订时保持待处理，等下一次同步。使用相同数据重放已提交的 ID，会得到同一修订。 |
| `fork` | 从已有修订创建命名分支。个人分支已前进时，基于旧分支头的并发编辑另存到新分支，后续依赖它的提交也会进入该分支。 |
| `merge` | 同时核验主线和个人分支的预期修订。结果有两个父修订。发生分歧时，必须明确选择 `current` 或 `incoming` 对应的整份画张。分支头改变后须重新比较。 |
| `history` 和 `restore` | 查询某资产存储的所有检查点和已提交修订。可将任一检查点恢复到新文件，当前镜头和已有目标文件保持原样。 |

## 边界

参考端使用私有本地 SQLite 文件，需显式运行 `sync`。它不启动网络监听器，也没有服务端认证和用户权限控制。正式接入方负责认证、资产授权、快照及回执传输。仓库和发件目录应保持私有。远程分支名不会用作本地路径。

共享快照包含画张已生成的外观，排除私有对象参数和原始平面。参考端将图像作为不透明字节存储，无法按图层、像素或笔画自动合并 CEL 和 DGA。发件目录保留已确认的快照，空间占用随捕获次数增长。辅助进程可能在一次捕获发布完成前停止。只消费包含完整 `checkpoint.json` 的目录。
