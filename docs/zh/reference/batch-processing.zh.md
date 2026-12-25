# 运行与保存批处理配方

[English](../../reference/batch-processing.md) · [文档索引](../README.zh.md)

在 STAR 的批处理面板中，可以预览对已打开画稿的修改。要对文件、文件夹或 CEL 序列运行配方，请用 `paintman_process`。**创建配方时，若要另存结果，请指定 `--batch-output`。** 省略它表示原地替换，包括递归发现的文件。

## 在 STAR 中预览配方

1. 在[批处理面板](../../../src/studio/app/batch_panel.cpp)切换到配方页，添加步骤或加载含有 `pref.pff` 和 `BatchList1` 的目录。保存配方时选择父目录，STAR 会写入其下的 `BatchSet`。
2. 选择当前画稿、选中的曝光、当前轨道已曝光的画稿、整个工程、胶片选区或整条轨道。同一张画稿重复曝光只处理一次。请选择可编辑的画稿。配方遇到固定画稿、只读参考图、笔墨数据不匹配的画稿或带笔墨数据的平面时会报错。
3. 预览会在后台对副本执行步骤。核对修改张数，再应用或放弃结果。检查期间若目标发生变化，请重新预览。应用后修改的是已打开的文档，需要保存工程才能保留改动。

STAR 按所选画稿执行，忽略配方中的文件路径。独立的线稿处理页可以跳过受保护的画稿。

## 旋转一张画稿并另存到新目录

在仓库根目录创建只有一个操作的列表。`30` 表示向左旋转，后面的 `-` 表示采用默认参数。`batch-files` 输出位置的 `-` 表示使用配方指定的目标。

```sh
out=$(mktemp -d)
src=tests/fixtures/brush_b_guard_repair.cel
mkdir "$out/images"
build/core/paintman_process - "$out/recipe" batch-set-prefs \
  --batch-input "$src" --batch-item 30 - --batch-output "$out/images" \
  --batch-prefix A --batch-number 7 --batch-number-kind 0
build/core/paintman_process "$out/recipe" - batch-files --list 0
build/core/paintman_inspect "$out/images/A0007.cel"
```

结果中 `saved_files` 应为 1，输出尺寸为 1654 × 2340。在同一终端中运行下一条命令，可把相同配方应用于一张指定画稿，另存为其他文件。

```sh
build/core/paintman_process "$out/recipe" "$out/single.cel" batch-current --document "$src"
```

按执行顺序重复传入 `--batch-item KIND PFF`。没有显式步骤时会插入连续填充，并接受 `--prefs`、`--fill-row` 和 `--fill-family`。两种指定方式不能混用。`batch-files`、`batch-current` 和 `batch-sequence` 用 `--list` 选择列表，`batch-set-run` 和 `batch-set-run-native` 用 `--batch-list`。两者都从 0 开始。参见[命令行示例](../../../tests/batch_workflow_cli_contracts.cpp)和[参数解析](../../../src/cli/process.cpp)。

## 选择输入并判断何时保存

[执行器](../../../src/workflow/batch_set.cpp)要求实际存在的首项是输入（种类 1），末项是输出（种类 2）。初始状态为 `1219`，每个启用的中间步骤都会替换该状态。只有 `2` 会中止列表。最终状态 `1` 可能表示跳过，也可能已经成功插入调整图层。检查各 `BatchFileOutcome` 的 `saved` 可知哪些文件已经写入。

| 输入的 `SourceKind` | 选择与保存规则 |
| --- | --- |
| 0 | 重复传入 `--batch-input`，按顺序处理指定文件。每个完成的结果都会保存，即使没有启用任何步骤或最终状态为 1。 |
| 1 | 重复传入 `--batch-folder` 指定递归根目录。轮到各目录时才扫描，先目录后文件，组内沿用系统枚举顺序。仅最终状态为 1219 时保存。 |
| 2 | 创建时传 `--batch-source 2` 和文件输入。运行 `batch-sequence` 时重复传入 `--frame` 路径。仅最终状态为 1219 时保存。 |
| 3 | 文件执行器直接返回成功，不处理文件，也不等待。 |

文件夹扫描只考虑具有类别 1 写入器的文件。它跳过隐藏项和以 `_` 或 `-` 开头的文件，同样前缀的目录仍会进入。根目录重叠时可能再次处理同一文件。空目录不消耗编号。序列的 `--current` 从 0 开始，`--first` 与 `--last` 从 1 开始且包含两端。任一端为零时选取整个序列。取消后可检查 [`BatchSetResult`](../../../include/retas/batch_set.hpp) 中的恢复状态。

`execute_batch_set_current` 忽略配方中的输出和等待时间。随后 [`batch-current`](../../../src/cli/batch_workflow.cpp) 可将文档写到命令行指定的目标。传 `-` 会跳过这次写入。明确指定输出路径可能覆盖已有文件。`batch-current` 和 `batch-sequence` 写回已打开的同一路径时先逐字节核对原文件，两者都会拒绝以符号链接为目标。

当前文档按操作保留历史，文件和序列运行关闭外层历史，滤镜及线稿操作仍记录自身的修改。

## 推算输出文件名

| 输出的 `SourceKind` | 选项与结果 |
| --- | --- |
| 0 | `--batch-output` 配合前缀、编号和编号方式，把编号文件写在同一层。编号方式 0 递增，其他值递减。 |
| 1 | 仅指定 `--batch-output` 时，沿用输入主文件名，使用指定的扩展名。文件夹输入保留相对父目录。 |
| 2 | 省略 `--batch-output` 时按输入格式原地替换。`batch-files` 在替换前核对文件身份和内容。 |

输出目录必须已存在。独立输出默认写 `.cel`，即使输入是 DGA。`--batch-extension` 需要独立的输出目录和可用的写入器。编号 7 写成 `0007`，负七写成 `-0007`。超出 -9999 到 9999 的编号用过后归零。`--batch-divide` 非零时主号固定，可以省略 `--batch-number-kind`，子号从 `_01` 到 `_99` 循环。只有保存成功才推进编号，跨根目录延续，每次运行重新开始。

输出 0 和 1 会扫描一次输出目录中的 MNG 目录表。调用方若提供 `runtime.output_catalog`，即使为空也跳过扫描。没有管理文件时，编号输出使用 `LayerName`。存在管理数据时，改用 `CutFolderName`，并取完整文件夹名与之匹配的首个目录，区分大小写且比较扩展名。无匹配时仍用配置的路径，前缀仍是 `CutFolderName`。扫描可能在保存首张图像前更新 CF06 元数据。参见[路径选择测试](../../../tests/batch_set_catalog_contracts.cpp)。

## 选择操作并提供参数

[步骤参数](../../../src/io/preferences/batch_operation_preferences.cpp)前有 41 条公共记录。前四项控制启用、焦点、`ShowDialog` 与 `OwnSetting`，随后是 18 对图层类型开关与 `MakeAdjust`。按类型筛选时，图层类型须精确匹配，并同时启用 `Select` 和 `Check`。只启用步骤可能仍无目标。

| 按顺序排列的种类 | 操作和关键参数 |
| --- | --- |
| 3–6 | 对比度、自动对比度、色调曲线、色阶。曲线存四个计数和 128 个坐标点，每点八字节，仅使用有效点。 |
| 7–11 | 弱模糊、强模糊、弱锐化、强锐化、反相。反相通常处理非零透明度像素的 RGB，模式 4 只处理透明度。 |
| 15–18 | 反遮罩锐化、高斯模糊、HSV、色彩平衡。`use_millimeters` 选择毫米或像素半径。 |
| 19–21 | 线宽、平滑线条、除尘。线宽处理符合条件的整条线，忽略标记。平滑处理可见的矢量线稿平面。 |
| 22–25 | 颜色替换、连续填充、限定颜色喷枪、拆分或转移。各行按存储顺序执行。 |
| 26–27 | 改尺寸或分辨率。尺寸单位 0 使用 `ViewWidth` 和 `ViewHeight`。分辨率操作直接采用像素尺寸，不重采样。保留字段拼写 `ViewResolutiont`。 |
| 28–31 | 水平翻转、垂直翻转、左旋、右旋。作用于整页，包括隐藏图层。旋转交换宽高。 |
| 32、34 | 转为上色层或普通光栅层。`LeaveSrc` 控制保留源层。DGA 模式 2 跳过转换。 |
| 33 | 改余白。改变画布大小会移动原点并清空历史。修改分辨率也会清空历史。 |
| 35 | 设置图层可见性。即使数值相同也会标记为已修改，不新增撤销记录。 |

种类 3、5、6、15–18 和 21 在 `OwnSetting=0` 时，原始配方需要 `--global KIND PFF`。原生加载时一次性读取对应的 `Filter` 设置。`ShowDialog=1` 要通过 `--settings ITEM PFF` 提供确认后的参数。ITEM 是包含输入在内、从 0 开始的位置。`--global` 和 `--settings` 适用于 `batch-files`、`batch-current` 和 `batch-sequence`。要求弹出对话框而完全没有参数提供器时，执行前就会报错。已配置提供器但缺少某一项参数时，该步以状态 2 取消。执行器只在私有副本上应用这些参数。

[限定颜色喷枪](../../../src/workflow/batch_columns.cpp)每行都先固定输入，只对列出的颜色类别求均值。矢量区域在同一行、同一平面内共用一幅嵌入纹理。转移在 64 位存储中也每步复制四字节，再把源写成 `00FFFFFF`。颜色列操作全部行成功后才生效。[滤镜](../../../src/workflow/batch_operation.cpp)逐层提交，后续失败时已完成的修改可能仍留在当前文档。参见[操作测试](../../../tests/batch_operation_contracts.cpp)。

## 读取与复制配方目录

[`BatchSetArchive`](../../../include/retas/batch_set_archive.hpp) 接收下图中的 `BatchSet` 目录。原生命令接收它的**父目录**，即全局偏好根目录。目录编号和键名后缀从 1 开始。

```text
BatchSet/
  pref.pff
  BatchList1/
    pref.pff
    BatchItem1/pref.pff
    BatchItem2/pref.pff
    BatchItem3/pref.pff
```

根文件依次存 `BatchSetCount`、`BatchListKindN` 与 `OpenFolder`。列表存 `BatchListCount`、`BatchListName`、`BatchListFocus` 和 `BatchItemKindN`。输入包含 `SourceKind`、焦点字段、`ADFFlag`、`FileCount` 和 `FilePathN`，随后是 `FolderCount` 和 `FolderPathN`。输出依次存 `SourceKind`、`LayerName`、`DivideFlag`、`Path`、`NumberKind`、`WARN`、`Number`、`Extension`、`CutFolderName` 和 `WaitTime`。

- [原始目录复制](../../../src/io/preferences/batch_set_archive.cpp)用 `batch-set-copy` 保留未知文件、未用目录、重复记录和编号空位。缺失输入路径按空串处理。编辑已知字段使用 ASCII。省略可选值会保留原字段，显式空字符串写成单个空格。
- [原生加载](../../../src/io/preferences/native_batch_set_preferences.cpp)跳过缺失目录，目录存在但缺文件时采用默认值。非空列表的焦点落在最后一个实际条目。缺失输入路径沿用前一个值，从文件切换到文件夹时仍沿用。若两个计数均为 2，仅有 `FilePath1=A` 和 `FolderPath2=B`，则得到 `[A,A]` 和 `[A,B]`。单个空格会清除沿用值。
- `batch-set-copy-native` 要求 `OpenFolder` 和所有输出字段都有值。可用 `--batch-open-folder`、`--batch-output`、`--batch-prefix`、`--batch-number` 与 `--batch-number-kind` 补齐默认值，已有字段优先。写入器先验证，再依次关闭条目、所属列表和根。后续失败时已写入的文件保留。详见[原生偏好规则](preferences.zh.md)和[测试](../../../tests/native_batch_set_preferences_contracts.cpp)。

## 解析原生输出目录

在同一终端继续。下面创建一个水平翻转的原生配方，查看解析出的路径再运行。

```sh
build/core/paintman_process - "$out/native" batch-set-prefs-native \
  --batch-input "$src" --batch-item 28 - --batch-output "$out/images" --pref-code-page 65001
build/core/paintman_process "$out/native" - batch-set-resolve-native \
  --batch-documents "$out" --pref-code-page 65001
build/core/paintman_process "$out/native" - batch-set-run-native \
  --batch-documents "$out" --pref-code-page 65001
```

解析时须给 `--batch-documents` 指定绝对路径。解析和原生运行都处理每一个实际存在的输出，包括原地输出。路径缺失或不存在时使用 Documents，且不扫描这个回退目录。已有目录的目录表非空时，以首个目录名作为 `CutFolderName`。解析到 `-` 会报告 JSON，仍可能更新 CF06。解析到目录会写入规范化后的偏好。

原生配方保留指定代码页的字节，默认是 ASCII 20127。`batch-files`、`batch-current` 和 `batch-sequence` 需要同时传入 `--native` 与 `--pref-code-page` 才能选择代码页。路径须能无损转换。在 POSIX 上运行前应先映射 Windows 路径。保存时去掉普通路径末尾的反斜杠，保留盘符根目录以及 CP932 `83 5C` 这样的双字节字符。参见[代码页与路径测试](../../../tests/batch_locale_contracts.cpp)。

## 处理冲突与取消

`batch-files` 在开始处理显式文件列表或每个递归根目录前核对独立输出文件名。已有目标、重名、大小写别名、符号链接和特殊文件都可能使运行中止。例如单个根目录有 100 个文件且主号固定时，`_01` 会重复。请分批使用不同主号或输出目录。

[每个文件](../../../tests/batch_driver_contracts.cpp)单独保存。保存后执行器把输入路径传给 `file_completed`，再按正数 `WaitTime` 等待相应秒数。回调报错、取消或后续打开失败都保留已完成的文件。重试前请核对 `path`、`output_path`、`saved` 与 `native_status`。配方和借用的序列须保持有效，运行回调时不要并发修改它们。

若原始归档的目标已存在，只能写回加载后未变的源目录，也可另选新目标。macOS 和 Linux 需要支持目录原子交换。Windows 和 FreeBSD 分两次改名，两次之间原目录名短暂缺失。回滚失败时错误会指出备份位置。请保留备份，恢复前检查目标位置是否已出现新目录。清理报错时也要确认新目录是否已发布。参见[归档测试](../../../tests/batch_set_archive_contracts.cpp)。
