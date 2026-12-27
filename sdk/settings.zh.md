# 声明 STAR 插件设置与分发安装包

[English](settings.md) · [SDK 指南](README.zh.md) · [设置结构](settings.schema.json) · [画稿实验室清单](examples/workbench.json.in) · [C++ 实现](examples/workbench.cpp)

在 ABI 2 清单里添加 `settings` 并申请 `ui`。STAR 在 **偏好设置 > 插件** 绘制页面、校验输入，按插件 ID 保存配置，并用 `params.settings` 把配置传给插件。使用这套接口无需链接 spiderUI 或注册窗口。

## 声明设置页

把下面的对象作为 `settings` 的值。编辑器为 `adjust` 生成开关。关闭后滑块变灰，数值保留。`width` 的两个选项分别对应整数，传给插件时仍是整数。

```json
{
  "version": 1,
  "title": {"en": "Ink", "zh-Hans": "墨线", "ja": "ペン"},
  "panels": [{
    "id": "pressure",
    "title": {"en": "Pressure", "zh-Hans": "压感", "ja": "筆圧"},
    "sections": [{
      "title": "Response",
      "items": [
        {"key": "adjust", "title": "Adjust pressure", "type": "boolean", "default": true},
        {
          "key": "weight", "title": "Strength", "type": "integer",
          "default": 50, "min": 0, "max": 100, "step": 5,
          "ux": {"control": "slider", "unit": "%", "enabledWhen": {"key": "adjust", "equals": true}}
        },
        {
          "key": "width", "title": "Width", "type": "integer", "default": 2,
          "choices": [{"title": "Fine", "value": 1}, {"title": "Wide", "value": 2}],
          "ux": {"control": "segments", "help": "Applies to new strokes."}
        }
      ]
    }]
  }]
}
```

插件、页面和配置项使用稳定的标识符。长度为 1 至 128 个字符，可用 ASCII 字母、数字、点、下划线和连字符。同一插件的所有页面共用配置项键名空间。正整数 `settings.version` 标识持久化配置结构，和安装包版本、扩展接口版本分别管理。

标题和帮助可以是纯文本，或包含 `en`、`zh-Hans`、`ja` 中一项或多项的非空对象。编辑器依次尝试当前语言、英文和可用译文。按 UTF-8 字节计，每个标题最多 256 字节，页面 `description` 或 `ux.help` 最多 512 字节，`ux.placeholder` 最多 160 字节，`ux.unit` 最多 24 字节。

| 类型与默认控件 | 其他控件 | 约束 |
| --- | --- | --- |
| `boolean`，`toggle` | 提供选项后可用 `select` 或 `segments` | 使用 JSON 布尔值。 |
| `integer` 或 `number`，`number` | `slider`、`select`、`segments` | 取值范围在 ±10⁹ 内，包含上下限。滑块须有 `min`、`max`。步长从 `min` 或零算起，滑块的步长须整除整个范围。整数项的上下限和步长也用整数。 |
| `string`，`text` | `color`、`file`、`folder`、`select`、`segments` | 默认上限为 4096 个 UTF-8 字节。可用正整数 `maxLength` 降低上限，用 `required:true` 要求非空。颜色格式为 `#RRGGBB`。路径选择器需要 `file.read` 或 `file.write`。 |

每项须有 `key`、`title`、`type` 和有效的 `default`。声明 `choices` 后默认使用下拉框，可用 `ux.control` 指定分段选择。各选项的 `value` 类型与配置项一致，取值唯一。下拉框最多 128 项，分段选择最多 6 项。单位仅用于没有固定选项的数值项。占位提示可用于文本、数值输入和路径项。

`ux.visibleWhen` 和 `ux.enabledWhen` 都把一个开关或选项的值与合法的 `equals` 值比较。引用项可以在另一页。循环引用、未知键名和不兼容的控件会使声明校验失败。项被隐藏或停用时保留最后一个合法值。

每个插件最多 16 页，每页最多 32 个分组，每组最多 128 项，合计最多 256 项。各列表均须非空。编码后的 `{version,values}` 记录上限为 65,536 字节。编辑时可用[设置结构](settings.schema.json)检查结构，并用 `star_sdk_host --check` 校验字节上限、类型、引用、权限和值。

## 添加直达按钮和变更通知

可在 `contributes` 添加以下两个可选条目。按钮需要 `ui`，事件还需要 `events`。按钮指向本插件的一个页面 ID，放在允许追加控件的位置。该按钮省略 `command`、`args` 和 `replace`。

```json
[
  {"kind":"button","id":"openInk","title":"Ink preferences","slot":"star.panel.tools","settingsPanel":"pressure"},
  {"kind":"event","id":"inkChanged","title":"Ink settings","topic":"settings.changed"}
]
```

常规调用也会携带本插件生效的设置。将滑块改为 75 后，通知内容如下。

```json
{
  "method": "invoke",
  "params": {
    "id": "inkChanged",
    "kind": "event",
    "input": {"topic": "settings.changed"},
    "settings": {"version": 1, "values": {"adjust": true, "weight": 75, "width": 2}}
  }
}
```

处理 `invoke` 时读取参数。没有设置声明的模块仍接收 `id,kind,input`。缺失或无效的字段单独采用默认值。配置结构版本不匹配时，整份配置采用默认值。兼容地新增字段时保留版本。旧值的含义会发生变化时再更新版本。

编辑器在切页时保留草稿，点 **取消** 放弃修改。保存或仅本次使用成功后，宿主发布通过校验的配置。只有已启用插件生效的配置发生变化时，该插件才收到 `settings.changed`。此回调没有编辑器操作权限，适合刷新插件本地状态。运行中的后台任务和媒体流沿用启动时的快照。[WAV 解码器](examples/media.cpp)在下次打开流时使用新的每包采样数。

`system.describe` 的 `settings` 对象返回 `schema`、`editor`、`bytes` 和 `controls`。无界面宿主可用 `--settings /absolute/path/to/settings.json` 读取 STAR 配置内的 `pluginSettings`，启用模块仍须显式提供 `--enable-plugin` 和 `--plugin-grants`。设置以普通 JSON 保存在本地，可随备份传递。请另行保存凭据。

## 描述安装包及依赖

以下成员适用于一份 macOS arm64 清单。可用[审片](examples/pipeline.json.in)和[画稿实验室](examples/workbench.json.in)验证插件间调用。

```json
{
  "version": "2.3.1",
  "authors": ["Art tools team"],
  "tags": ["Drawing", "Review"],
  "description": "Review drawings and send approved work to an archive.",
  "installHint": "Choose an archive folder before binding a drawing.",
  "platforms": ["macos-arm64"],
  "requires": [
    {"plugin": "studio.sample.workbench", "id": "stats", "version": 1,
     "ranges": [{"minimum": "1.0", "maximum": "2.0"}]},
    {"plugin": "studio.example.archive", "optional": true,
     "ranges": [{"minimum": "3.1", "maximum": "3.5", "includeMaximum": true}, {"minimum": "4"}]}
  ],
  "conflicts": ["studio.example.legacy-review"]
}
```

- 安装包版本默认为 1，可填正整数或一至三段无符号十进制数字组成的字符串，各段用点分隔。管理器按数值比较，缺少的段补零。每个扩展接口的 `version` 仍用正整数。
- `author` 表示单个作者，`authors` 和 `tags` 为字符串数组。每个标签是一条完整的 UTF-8 字符串，允许包含空格和标点。筛选时，包含与排除两栏分别组合该栏内的标签和作者。个人标签保存在本机偏好的 `pluginManager.tags`，也随插件备份转移。编辑个人标签不会修改清单及其指纹。`platforms` 限定构建目标，如 `macos-arm64`、`windows-x64`、`linux-x64` 或 `freebsd-x64`。原生二进制格式足以判断兼容性时可省略。
- 每个依赖须指定 `plugin`。依赖公开服务时，同时填写服务 `id` 和精确的接口 `version`。`ranges` 的每个区间至少指定上限或下限，默认含下限、不含上限。用 `includeMinimum` 和 `includeMaximum` 调整端点，命中其中任一区间即可。
- 启用插件时，管理器会一同勾选符合条件的必需依赖。停用或卸载被依赖的插件会联动停用必需它的插件。可选依赖缺失时主插件仍可运行。调用不在声明范围内的可选服务会返回 `STAR_UNSUPPORTED`。互斥插件、竞争同一替换位置的插件和形成必需依赖环的插件不能同时启用。

## 打包和安装

按 [SDK 指南](README.zh.md)构建示例，在 SDK 目录运行以下命令。输出文件须尚未存在。

```sh
star_sdk_host --check --plugins build/client/providers
python3 python/star_plugin.py pack build/client/providers/workbench.retas-plugin.json build/lab.zip
```

每个 ZIP 内放一份 UTF-8 `*.retas-plugin.json` 和同目录下的原生库。清单中的库名只写文件名。分发合集可在外层 ZIP 放入各插件的原始 ZIP。若合集直接包含多组清单和库文件，管理器会按插件分别打包。管理器读取未加密的普通文件，支持存储和 Deflate 压缩。包内路径须相对且不分大小写时仍唯一。附带说明可保留在归档内，运行时依赖需单独安排。加载器从校验过的库字节生成私有副本并加载。

打开 **插件管理器 > 从安装包安装**，或把 ZIP 拖入管理器。选中一行，按需点 **启用**，核对依赖后点 **应用更改 > 应用**。新插件默认停用，启用时逐个确认权限。STAR 在本机偏好中记录清单和代码的联合指纹、已授权权限以及运行方式。代码、清单、权限或信任级别变化时须重新确认。完整备份携带期望的启停状态和运行方式，执行许可由本机决定。

每次最多选 256 个文件、导入 256 个包。每个 ZIP 最多 1024 个条目。单插件 ZIP 和原生库各不超过 128 MiB，清单上限为 1 MiB。所选文件合计和解包后的插件内容合计各不超过 256 MiB。嵌套解压和重复读取还共用读取额度。较大的合集请分批导入。
