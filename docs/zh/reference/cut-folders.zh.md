# 打开、新建和刷新 RETAS 镜头

[English](../../reference/cut-folders.md) · [文档索引](../README.zh.md)

在 STAR 中打开镜头目录、其中的 `.mn6` 或指定的 `.sxf`。要找某格曝光对应的画稿，先看律表列名，再到对应的画稿目录查 `cfinfo.cf6` 登记的编号。编号、文件名和胶片位置彼此独立。例如 `A012.cel` 可以登记为 `7`，放在位置 3。

## 定位工程和律表

```text
CUT/
  CUT.mn6
  CUT.sxf
  CUT.sxf.retas.msgpack
  Layout/
  BG/
  Key Animation/A/
  Inbetween/A/
    cfinfo.cf6
    A012.cel
```

[STAR 工程读取器](../../../src/studio/project/storage.cpp)将选中 MN6 视作打开其父目录。目录只有一份 SXF 时优先使用它。缺少 SXF 时，依次查找唯一的 XDTS、唯一的 `.ats.json`。出现多个候选时直接打开想用的律表。扫描会跳过符号链接以及另含工程的目录。单独打开散放的律表时，默认只查找相邻的已知素材目录。同名 MN6 或原生作画目录可将搜索范围扩展到整个镜头。

STAR 保留索引原始字节。默认编码为 UTF-8 时，它从选中律表的同名 MN6 判断目录所用语言。无律表时按目录名查找。只有律表、尚无画稿的工程可以从对应的 MN6 取得纸张尺寸。STAR 在律表旁的 `<sheet>.retas.msgpack` 保存附加工程信息。没有律表的目录使用 `retas-studio.msgpack`。参见[时间轴保存](../../../src/studio/project/timeline_save.cpp)与[工程交付](../../../src/studio/project/delivery.cpp)。

[STAR 工程包](../../../src/studio/project/package.cpp)的 `.star` 和 `.zip` 都使用 ZIP 容器。可以把一份 SXF 放在根目录，也可以用单一目录包住整个镜头，把一份 SXF 直接放在该目录下。没有 SXF 时需要画稿或交换格式律表。读取器支持存储和 Deflate 压缩，解包前检查名称和重复路径，解到私有目录，替换包前再次检查源文件。加密条目、链接和逃出根目录的路径会被拒绝。

[胶片面板](../../../src/studio/app/film.cpp)可以按时间轴文件夹归类画稿，支持摄像机和嵌套分组。其余 Stylos 画稿按实际顶层目录归类。目录或 ZIP 根下未分配的散图列在**其他**中，浏览散图不会添加曝光。完整原生交付会创建上面的四类目录，并为作画列写索引。部分轨道导出保留完整 SXF，跳过未选轨道的空索引。重号时按登记先后匹配，显示位置由 `position` 决定。

STAR 在工程元数据的 `workTimeMs` 中保存累计作画毫秒数。`CUT.sxf` 对应 `CUT.sxf.retas.msgpack`。无律表目录使用 `retas-studio.msgpack`。ZIP 和 STAR 工程将元数据保存在包内。重新打开会恢复计时。写入作画时间不会改变原生曝光格。

## 添加和重命名轨道

在胶片面板、律表或时间轴选择**添加轨道**，输入文件夹名，按回车确定。新轨道起初没有曝光。在已分组的 CLIP 工程中，从胶片面板的分组标签页添加轨道，动画文件夹会放在该组内。

双击胶片面板的轨道名或律表的列标题即可改名。也可以在时间轴上右键点击轨道，选择**重命名轨道**。名称不可用时，STAR 会保留对话框并全选输入内容，直接键入新名称即可。名称需要能用工程编码保存，并符合文件系统的命名规则。避开 Windows 保留名、路径分隔符和末尾的空格或句点。

保存原生镜头时，STAR 会同步更新 SXF 中配对的原画列、动画列及对应的画稿文件夹。画张文件名、登记顺序、曝光和目录中的其他文件都会保留。ZIP 和 STAR 工程包也按此方式处理。CLIP 文件会写入动画文件夹名。若保存前已有其他程序创建了同名目标，STAR 会保留该目标并提示冲突。

胶片面板默认从 CLIP 图层堆叠的底部开始排列。用排序按钮可同时反转本面板的分组标签和轨道顺序，**其他**仍排在最后。顺序随工作区保存，每一轨内的画张顺序、律表曝光和图层叠放关系保持不变。

如果工程已绑定匹配的 ATS，保存时也会同步更新轨道名称并添加空轨。原有人员、任务 ID、分配和完成状态都会保留。STAR 会先核对工程标识和轨道结构，再将改动写入最新的任务数据。如果另一端也修改了轨道结构，请先处理冲突。ATS v1 最多支持 32 条轨道。

## 建立带律表的镜头

在仓库根目录准备好 `build/core/paintman_process` 后，切换到空白工作目录。下文及相关页面的命令假定程序在 `PATH` 中。九个十六进制字符串分别为[镜头元数据](cut-metadata.zh.md)中的九条工序记录命名。

```sh
export PATH="$PWD/build/core:$PATH"
mkdir -p work
cd work
paintman_process - . score-cut-create --mn6-kind 1 --root-name CUT \
  --root-layers 2 --frames 24 \
  --mn6-label-hex 4c4f --mn6-label-hex 4b4559 --mn6-label-hex 494e42 \
  --mn6-label-hex 53504543 --mn6-label-hex 5041494e54 --mn6-label-hex 4658 \
  --mn6-label-hex 4247 --mn6-label-hex 434845434b --mn6-label-hex 43414d
paintman_process CUT/CUT.sxf - score-context
```

此例新建 24 帧的镜头，原画、动画各两列。关联律表时打开包括 Layout 和 BG 在内的六个目录。[工作流](../../../src/workflow/score_workflow.cpp)先创建目录，再分别报告 `created`、`score_created` 和 `error`。律表创建失败时目录仍在。只创建目录结构和元数据可用 `cut-root-create`，沿用根目录选项，去掉 `--frames`。此时要等到展开子目录才会创建 CF06。

[CutFolderRoot::create](../../../src/io/project/cut_folder_root.cpp)要求父目录已存在。目标已存在时返回空的可选值。它先检查各路径分量和目录规划，再创建目录并立即保存。失败时只尝试清理本次新建的目录树。用 CT06 文件代替输入 `-` 可提供类型和部分 RootInfo 字段，`--mn6-kind` 可覆盖类型。新根的 `field_34=24`，工序重新初始化，模型为空，有一个空铅笔组。

显式指定的 `--root-name` 优先。否则 `cut_folder_name` 将 `text_04/10/1c/28` 分别用作前缀 P 和 M1/M2/M3。开头的数字至少补足 3/3/4 位并保留后缀，空字段按零处理，其余文本原样使用。输入 `Project/3/7/12` 时，`--root-name-kind` 从 0 到 3 依次得到 `C-007-0012`、`007-0012`、`003-007-0012`、`Project-003-007-0012`。补零只影响目录名。

令 `N` 为 `layer_count`。`omit_background` 非零时 `B` 为 1，否则为 0。这个开关调整循环上限。

- 类型 1 创建 Layout、BG 和两个作画目录，各作画目录下创建编号 1 至 `N-B` 的子目录。除类型 2 外，其他类型也采用这一创建布局。
- 类型 2 创建 `-LO` 和编号 0 至 `N-B` 的目录。以 `A` 为例，两个标志任一启用都会创建 `A/A`，`--root-key 1 1` 再建 `A/A+`，`--root-inbetween 1 1` 再建 `A/A-`。空标志数组按全零处理，非空数组须覆盖全部索引。
- `cut_folder_layer_name(0)` 为 `-BG`。正数 `i` 先把 `i-1` 除以 26。当商和 `0x40 + 商` 的低字节均非零时，用该低字节作前缀，再接 `A + 余数`。因此有 `26=Z`、`27=AA`、`702=ZZ`、`703=[A`、`4993=A`。创建时会拒绝不安全的名称，例如编号 729 含分隔符。

## 关联镜头并展开画稿目录

用 [retas_core](../../../include/retas/cut_folder_root.hpp) 在后台读取时，访问索引期间要保留根对象和子目录视图。以下片段使用上例的工作目录。

```cpp
#include "retas/cut_folder_root.hpp"

std::size_t count_folders() {
    retas::CutFolderRootLoadSettings options;
    options.model_root = R"(C:\CUT)";
    options.read_only = true;
    auto root = retas::CutFolderRoot::load("CUT/CUT.mn6", options);
    root.expand_children(0, {{"png", "tga"}});
    auto count = root.child_count();
    root.close();
    return count;
}
```

[目录识别](../../../src/io/project/cut_folder_root_load.cpp)按宿主枚举顺序扫描直接可见的普通文件。最后一个 MN6 优先于最后一个 MNG。识别时完整加载选中的 MN6，返回文件内的类型。普通失败返回类型 0、路径和错误。只有 MNG 时，解析前即可返回类型 2。没有候选时返回类型 0 和空路径。显式 `load` 仅将扩展名为 `.mng` 的文件按管理数据读取，忽略扩展名大小写，并绑定该文件与同名 MN6 目标。读取类型不为 1 的 MN6 时，配对父目录中首个可见 MNG，文件主名可以不同。

普通识别和加载可能把生成的模型缩略图写回源图。展开目录可能写入索引。`read_only` 抑制这些自动写入，关闭时也跳过根保存。显式 `save()` 仍能写入，因此后台调用方只应使用读取接口。只想检查文件、不想绑定图像时可用 `mn6-info` 和 `cf6-info`。

新根的各组初始为空。[展开目录](../../../src/io/project/cut_folder_root_children.cpp)时，类型 1 取掩码低 16 位，低位全零表示全选。下表按查看和关闭顺序列出有效位。角色名区分大小写。

| 掩码 | 打开的目录 | 标志 |
| --- | --- | --- |
| 1 | `Layout` | `0x1001` |
| 4 | `Key Animation/<name>` | `0x1004` |
| 8 | `Inbetween/<name>` | `0x1008` |
| 2 | `BG` | `0x1002` |

类型 2 忽略掩码，统一使用动画组。跳过顶层名称恰为 `-Key` 的目录。每个可见目录只要含有可见子目录，就取这些子目录（`0x2018`），否则取目录自身（`0x2008`）。即使子目录全部打开失败，也不会回到外层。两种类型对末级名称 `Layout` 或 `-LO` 追加位 1，对 `BG` 或 `-BG` 追加位 2。其他类型没有展开规则。

组内依次排列 Layout/`-LO`、BG/`-BG`、Key Animation/`-Key`、Inbetween 和普通名称。同级先看 `compare_paths` 的返回值，零表示相等。缺省时按编码后的末级名称比较，忽略 ASCII 大小写。CP1252 按无符号高字节比较，UTF-8 按字节比较，支持的东亚代码页把映射后的双字节字符作为一个单元。相等时保留发现顺序。比较回调须维持严格弱序，且不得修改根对象和文件。

展开时移除选中组内已消失的路径，按组内编码后的相对路径复用已有对象。根目录消失时保留缓存。要发现新增图片或外部修改过的 CF06，先调用 `clear_children(mask)`，再重新展开。`child_folders()` 返回借用视图，排序和插入后仍有效，清除、移除或关闭时可能失效。

单个子目录打开失败时，跳过该目录并在 `child_failures()` 中记录原因。普通枚举错误会先关闭选中组再传出。排序逐组生效。取消或资源耗尽时保留已接纳的对象和已完成的写入。调用同步执行，调用方要串行访问对象、文件和共用的 `CelFolderBudget`。后者跨调用累计工作量和分配估值，失败后也保留计数。

## 刷新 CF06 并保存更改

[CelFolder::open](../../../src/io/project/cel_folder.cpp)只移除路径已消失的记录。仍存在的路径保留重复项、位置、标签和顺序，包括隐藏路径和目录。直接可见的普通文件按发现顺序追加，跳过符号链接、`.lnk` 和 `.tsf`。文件名区分大小写。其他可读图像扩展名省略开头的点。CEL/DGA 单独探测 `CCEL`/`CDGA`、不高于 `0x01ff` 的版本，跳过两段再扫描图层列表。遇到 `0x10040000` 家族或正常扫描结束即可接纳。

空索引从位置 0 开始。后续记录在末条位置上加一，必要时将 `field_70` 提高到新位置加一，使用有符号 32 位回绕。`set_position` 要求位置空闲、非负且小于 `INT32_MAX`，移动后稳定排序。自动编号取文件主名最后一段数字，去掉前导零，正数上限为 6000，后接至多两个位置的 ASCII 大写字母、数字、`+` 或 `-`。零对应空编号。双字节后缀字符不占位置。`A001a.cel` 得到 `1A`，CP932 下 `A12ソb.cel` 得到 `12B`，`A12!b.cel` 得到 `12`。

普通打开时立即补写缺失索引，空目录也如此。已有索引的变更要等到 `close()` 才写，未变更时保留原文件全部字节。文件只读时跳过写入，清除修改标记并设置 `write_suppressed()`。根的 `save()` 即使没有修改也会写元数据，先写 MN6，再写类型 2 已绑定的 MNG。MN6 只读时两者均跳过。每份文件单独原子替换。MNG 写入失败时保留新 MN6 和原有修改标记。

根的 `close()` 先保存已修改的元数据，再关闭子目录。即使 MN6 写入被跳过，也会关闭子目录。失败时保留出错对象和后续对象以便重试。成功后可重复关闭。析构和移动赋值都不会自动写入。

## 共用根对象或建立输出目录表

[根管理器](../../../src/io/project/cut_folder_root_manager.cpp)按获取顺序将请求的绝对路径与缓存的 `archive_path()` 比较，忽略 ASCII 大小写和末尾斜杠，保留 `.` 和 `..`。两次获取 `shot.mng` 可以产生两个同样指向 `shot.mn6` 的对象。随后请求 MN6 会命中第一个，即使文件还不存在。命中时沿用原设置和待写修改。每次 `acquire` 配对一次 `release`，成功后清空该指针。释放最后一个引用时先关闭，失败则保留指针和一个引用。关闭管理器会使已完成关闭的所有条目失效，无论引用数多少。

[BatchSet 目录扫描](../../../src/io/project/cut_folder.cpp)按发现顺序分别打开直接可见的 MNG。每个根按类型 2 规则展开，排序、追加路径再关闭。Windows 适配器可使用 Shell 排序。两份 MNG 可以列出两次相同路径。即使没有接纳任何目录，`management_found` 也可能为真。扫描路径不存在或指向普通文件时得到空目录表。

`load_native_batch_set_environment` 将缺失、为空或不存在的 Output 路径替换为指定的 Documents 绝对路径，并跳过对该回退目录的扫描。已有路径都会扫描，不受 SourceKind 和 DivideFlag 影响。首个目录的完整末级名称替换 CutFolderName，空目录表则保留原名。运行时路径和标志不写入 PFF。编码错误或 Windows 路径无法映射时会报错。

```sh
paintman_process CUT/Inbetween/A - cf6-refresh --cf6-image-extension png --pref-code-page 932
paintman_process CUT - mng-catalog --cf6-image-extension png --pref-code-page 932
```

使用 `cut-root-save` 保存前，先用 `cut-root-load` 检查 `model_failures` 和 `mng`。保存命令会先把已加载的模型列表写入 MN6，再显示失败信息。加载失败的模型条目不会写入。类型 2 镜头还会改写已绑定的 MNG，即使它与 MN6 不同名。只需复制原始文件时用 [mn6-copy](cut-metadata.zh.md)。

上例的类型 1 镜头没有 MNG，因此第二条命令返回空目录表。`cut-root-load`、`cut-root-save`、`cut-root-children` 和 `cut-root-cache` 接受 MN6 或 MNG，输出指定 `-`，并提供 `--model-root 'C:\CUT'` 和上面的九个标签。`cut-root-admit` 使用目录输入。依次指定 `--root-child-mask 4`、`--root-child-clear-mask 4` 和 `--root-child-mask 4` 可重新打开原画目录。缓存操作从引用编号 0 开始，依次执行 `--root-cache-acquire path`、`--root-cache-expand lease mask` 和 `--root-cache-release lease`。输出 `-` 表示返回 JSON，操作仍可能写入文件。

可按场景查阅[创建](../../../tests/cut_folder_root_contracts.cpp)、[加载](../../../tests/cut_folder_root_load_contracts.cpp)、[子目录复用](../../../tests/cut_folder_root_children_contracts.cpp)、[引用计数](../../../tests/cut_folder_root_manager_contracts.cpp)、[索引刷新](../../../tests/cel_folder_contracts.cpp)、[目录表](../../../tests/cut_folder_contracts.cpp)、[工程包](../../../tests/studio/package.cpp)和[交付](../../../tests/studio/delivery.cpp)测试。接下来可阅读[律表](exposure-sheets.zh.md)。
