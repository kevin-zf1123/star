# STAR 设置与原生偏好

[English](../../reference/preferences.md) · [文档索引](../README.zh.md)

要调整自己的工作环境，请打开 STAR 设置窗口。要读写 PaintMan 偏好目录，请把 `PrefInfo` 和 `Tool` 的**上一级目录**传给 `retas_core` 或 `paintman_process`。每个工具命令只写一个 `pref.pff` 文件。

## 只在本次启动中使用设置

改完设置离开页面时，可以放弃修改、仅本次使用或保存退出。保存其他页面时，STAR 会保留临时设置所在页面上次存盘的值。设置文件不可用时，需要该文件的页面会禁用保存。写入失败后提示框仍在，可以重试。

[STAR 启动参数](../../../src/studio/app/main.cpp)中的 `--settings file` 可指定 JSON 文件，`--history N` 可单独设置历史深度。[设置读写代码](../../../src/studio/app/settings.cpp)默认在以下目录下使用 `STAR/settings.json`。Windows 使用 `%APPDATA%`，macOS 使用 `~/Library/Application Support`，Linux 优先使用绝对路径 `$XDG_CONFIG_HOME`，否则使用 `~/.config`。各选项的处理见[退出提示框](../../../src/studio/app/settings_exit.cpp)。

## 管理桌面插件

在首页、**窗口 > 插件管理器** 或 **偏好设置 > 插件** 打开 **插件管理器**。默认快捷键在 macOS 上是 **Command + Shift + J**，在其他桌面平台上是 **Ctrl + Shift + J**。自定义快捷键在首页和工程内都生效。首页保留需要画稿的菜单命令，并将不可用项置灰。

双击已启用且有设置页的插件，或选中后点 **打开设置**。可搜索插件名、页名和配置项。用方向键、滚轮或滚动条浏览列表，窄窗口下使用页面选择器。切换页面或返回 **环境** 时，编辑器保留草稿。

**恢复本页默认值** 仅影响当前页。**保存偏好**、**仅本次** 和 **取消** 作用于整个偏好草稿。校验或写入失败后可修正并重试。提交成功前，运行中的插件继续使用原值。开发者可[在清单中声明控件](../../../sdk/settings.zh.md)。

### 安装、启用和切换版本

1. macOS 上将 `STAR.app` 和 `plugins/` 放在同一目录，如 `/Applications/star/`。移动或重命名后，默认目录跟随运行中的应用包。**插件目录 > 选择目录** 会把新位置加入草稿。应用后停用当前插件，保留原目录。启动时显式传入的 `--plugins` 优先。
2. 点 **从安装包安装** 多选 ZIP，也可将文件拖入列表。合集可以包含多个插件 ZIP 或多组清单与库文件。新插件默认停用。同一 ID 的其他版本可用于升级、降级或替换，操作前可在 **插件详情** 核对版本。
3. 选中一行后点 **启用**、**停用** 或 **移除插件**。勾选复选框可批量操作。表头复选框只选择可见行。启用插件会一同启用兼容的必需依赖。停用或移除其中一个必需依赖时，依赖它的插件也会停用。可选依赖允许缺失。移除受管包时保留个人偏好，移除手动安装的插件时保留库文件。撤销待导入项会保留本机已有的安装。
4. 七列分别显示插件、已安装版本、当前状态、待应用更改、依赖于、标签和作者。点表头排序，再点一次反转顺序。拖动分隔线调整列宽，双击分隔线适应内容。窄窗口可横向滚动，矮窗口的操作区可独立滚动。
5. 点 **应用更改** 核对完整草稿，筛选隐藏的更改也会列出。点 **应用** 逐项确认授权。**返回** 会清除本轮审阅中的授权。有草稿时关闭窗口，可选择 **继续编辑** 或 **放弃更改**。原生插件以当前系统账号运行。独立进程能减小崩溃的影响，仍可读写本机文件。请只授权可信的程序。

STAR 在本机偏好中保存已启用的插件。启动时核对目录选择、清单、代码、权限和运行方式。发生变化的插件会保持停用，等待重新确认。**重扫** 会重新读取当前目录并恢复仍然有效的授权。未使用持久化偏好时，可在本次会话启用已有插件。安装、替换和卸载需要可写的偏好文件和插件目录。

### 标签和筛选

选中插件，点 **编辑标签**。每次输入一条完整标签，按回车或点 **添加**，标签中的空格、逗号、斜杠和多语言文字都会保留。点标签右侧的关闭按钮移除该项。**使用插件原有标签** 会恢复清单中的值。点 **确定** 后再 **应用更改**。个人标签单独存储，编辑它们不会改动安装包或原有授权。

点 **筛选** 打开独立窗口。选择一个被依赖的插件，即可查看它本身及直接、间接依赖它的插件。右键点击该插件也能筛选。下拉框只列出当前列表中被其他插件引用的插件。可分别在 **包含** 和 **排除** 栏勾选标签和作者，每栏用同一个 AND 或 OR 规则组合该栏的所有条件。默认要求全部包含项命中，并移除命中任一排除项的行。选定的依赖本体始终保留。**确定** 应用筛选，**取消** 保留原条件，**清除筛选** 恢复完整列表并保留排序。

### 备份和恢复

先应用或放弃待处理的更改，再为备份选择一个新文件名。右键点击一行可备份单个插件。**备份全部插件** 包含所有已安装的插件，也包括筛选隐藏的插件。**配置备份** 可选择当前插件或全部插件的偏好。**校验受管文件** 检查已安装的清单、库文件和保留的原始包。

| 单个插件 / 全部插件 | 内容 | 适用场景 |
| --- | --- | --- |
| **备份此插件配置** / **备份全部配置** | `.settings.json` 文件，包含插件 ID、名称、版本、个人标签、声明式配置、启用状态和期望的运行方式。 | 恢复本机已安装插件的偏好。 |
| **备份此插件** / **备份全部插件** | `.backup.zip` 内含 `star-plugins.json`，每个插件在 `packages/` 下各有一份 ZIP，清单记录安装包 SHA-256。 | 更换机器或恢复到特定版本。 |

完整备份保留各插件的原始 ZIP。手动安装的插件由管理器重新打包清单和库文件，在记录中标记 `repacked`。备份可能包含个人路径，使用前请核对目标位置。外部素材、服务私有数据、另行管理的凭据和本机执行授权不随备份转移。

点 **恢复备份** 选择文件。备份里有多个插件时，勾选需要的项，点 **仅恢复勾选项**。打开 **插件详情** 可以跳过单个插件，也可取消勾选 **恢复此插件的配置** 来保留本机的值和个人标签。若该插件没有已保存的值，对应选项会将它恢复到默认配置。应用前请核对各项启停状态。

- 本机已有不同版本时，选择 **使用备份中的版本**、**保留本机版并停用** 或 **跳过**。跳过会保留已安装版本和状态。重装同版本可修复被改动的库文件或重建原始包缓存。
- 缺少必需依赖时，可继续导入兼容的包，或让依赖它的插件保持停用。插件冲突时停用一方，再核对联动更改。损坏或不兼容的包需跳过或从草稿中撤回。取消恢复会保留原状。
- 启用或保存失败时，管理器回滚本次安装，保留原来运行的模块。若其他程序干扰文件恢复，STAR 会报告存放原文件的目录。请解决文件冲突后再试。另一个 STAR 实例若要修改同一目录，须等前一次操作结束后重试。

## 从命令行修改工具预设

在仓库根目录运行已构建的 `paintman_process`。第一条命令使用默认值，第二条读回结果，修改一个字段并合并到同一文件。最后一条只打开并关闭写入器，不追加记录，文件内容保持原样。

```sh
prefs=$(mktemp -d)
build/core/paintman_process - "$prefs" line-smooth-prefs-native --smooth-level 7
build/core/paintman_process "$prefs" "$prefs" line-smooth-prefs-native --smooth-corner -3
build/core/paintman_process "$prefs" - pff-close-native
```

| 操作 | 相对根目录的文件 |
| --- | --- |
| `shape-prefs-native` | `Tool/ShapeTool/pref.pff` |
| `polyline-prefs-native` | `Tool/PolylineTool/pref.pff` |
| `line-prefs-native` | `Tool/LineTool/pref.pff` |
| `line-smooth-prefs-native` | `Tool/LineSmoothTool/pref.pff` |
| `gradation-prefs-native` | `Tool/GradationTool/pref.pff` |
| `stamp-prefs-native` | `Tool/StampTool/pref.pff` |
| `consecutive-fill-prefs-native` | `--pref-subkey 'BatchSet\BatchList1\BatchItem2'` 选择 `BatchSet/BatchList1/BatchItem2/pref.pff` |

命令行先关闭输入，再打开输出。合并时会保留**目标目录**中未被覆盖的未知记录。输入和输出目录不同时，只有命令能识别的字段会从源目录传过去。连续填充命令只处理指定条目，请先核对[批处理配方](batch-processing.zh.md)中的种类和从 1 开始的位置。

## 修改一个应用字段

下面的 C++23 函数只向 `PrefInfo/pref.pff` 写入 `UndoCount`，再以 10 为默认值读回。示例选择 UTF-8，使用已有目录时应指定该目录实际使用的编码。

```cpp
#include <retas/application_preferences.hpp>

std::int32_t update_history(const std::filesystem::path& root) {
    const retas::NativePreferenceEncoding encoding{65001};
    retas::save_application_preferences(root, {{"UndoCount", std::int32_t{20}}}, encoding);
    auto current = retas::load_application_preferences(
        root, retas::default_application_preferences(), encoding);
    return std::get<std::int32_t>(current.at("UndoCount"));
}
```

[应用偏好](../../../src/io/preferences/application_preferences.cpp)定义了 58 个字段。标志和计数用 `int32_t`，打包颜色用 `uint64_t`，`UndoTime` 和 `RasterDPI` 用 `double`，`NewFileName` 和 `VMFolderPath` 用 `std::string`。保存前先检查键名和类型，再打开文件。字段缺失或首次匹配的数值宽度错误时沿用调用方提供的值。加载保留整数和浮点原值，使用时再检查范围。

默认情况下，`next_document_name` 返回 `untitled0001`，把内存中的计数器推进到 2。计数为 -1 时返回 `untitled-001`。`IncrementFileNumber` 非零时在 9999 以下递增，为零时在 -9999 以上递减。要在下次启动时续用编号，需要保存新的计数。[保存画稿](file-io.zh.md)时请显式传入 `CelCompressLevel` 和 `RETASv5Compatible` 对应的选项。

调用方提供虚拟内存的默认参数。[字节存储](../../../include/retas/byte_storage.hpp)默认使用堆。调用方可通过 `configure_byte_storage` 启用策略并指定已有目录。默认阈值下，至少 8192 字节的分配计入常驻内存额度，超出额度时使用文件映射。策略变化只影响后续分配，后备文件操作失败会抛出 `std::bad_alloc`。

## 读取纸张尺寸

[纸张预设](../../../include/retas/paper_preferences.hpp)在 `PrefInfo` 中记录 `PaperCount` 和从 0 开始的 `PaperCurrent`。`PrefInfo/Paper1/pref.pff`、`Paper2` 等各自保存 `PaperName`、`PaperUnit`、`PaperResolution` 及十个长度。前两项是标准框宽高，随后依次是普通余白和电视框余白，各按左、上、右、下排列。

| 24 字节 PFF 长度对象中的偏移 | 小端字段 |
| --- | --- |
| 0 | `f64` 数值 |
| 8 | `i32` 单位，-2 保留初始单位 |
| 12 | 四字节填充，保存时写零 |
| 16 | `f64` 参考 DPI，仅正数生效 |

文档归档中的长度对象占 20 字节。[PFF 读取器](../../../src/io/preferences/paper_preferences.cpp)最多接受 256 项，跳过字段不全的纸张，再紧排有效项。索引达到或超过新数量时归零，访问数组前仍要检查负索引。没有有效项时恢复四个预设，选中索引 3，即 144 DPI、无余白的 1280 × 960 画布。保存时先逐张写入，再更新总数和索引。

[`paper_preference_base`](../../../src/document/paper_preferences.cpp) 按 `resolution / maximum_percent * 100` 计算有效 DPI。原始和有效 DPI 都须在 37.5–1440 之间。函数先分别舍入标准框尺寸与各边余白，按横纵画布比例缩放框区，再加上余白。位置 1–4 从左上角顺时针排列，5 居中。`BaseInfo` 的 4–13 项保留原始十个长度，0/1 和 14/15 保存完整尺寸，2/3 保存中心。可对照[纸张和标量示例](../../../tests/application_preferences_contracts.cpp)。

## 检查 PFF 记录

[`NativePreferenceHost::open`](../../../include/retas/native_preference_host.hpp) 接收根目录、已编码的子键、模式和可选代码页。模式 1 读、2 写、3 读。读取时目录不存在会返回 `nullopt`。目录存在而文件缺失或为空时能打开读取器，查询结果为空。新建文件后须重新打开。读取器在打开时记录长度，首次查询时缓存文件内容。

文件由连续记录组成。每条记录依次保存大端 `u16` 标签长度、标签字节、大端 `i16` 数据长度和数据字节。普通数值使用大端序。要按原始字节比较，包括内嵌 NUL 和零长度数据，请用[原始归档编解码器](../../../include/retas/preference_archive.hpp)。

- 原生查询从头扫描，遇到首个匹配项或解码后为空的标签即停。数值宽度不符会返回 `WidthMismatch` 和空视图。匹配成功的视图借用读取器缓存，若需保留请在关闭或析构前复制。
- 跳过未匹配记录时允许零长度，遇负数报错，越过文件末尾则返回缺失。匹配的字符串使用完整无符号 16 位长度。带 `used_work` 的重载跨查询累加扫描和复制量，发生异常时仍回写计数。
- `append_string` 把空值存成单个空格，读取时恰好一个空格会还原为空。标签和字符串取 NUL 前的部分，输入最多 65535 字节，编码后数据最多 32767 字节。

写入时会删除每个 CR 后的一个字节，末尾孤立的 CR 会报错。读取时在 CR 后写入 LF。若 CR 后第二个字节非零，读取器先把紧随的 C 字符串右移一字节，终止符留在原位。因此 `CR X` 读成 `CR LF`，`CR X Y` 读成 `CR LF X Y`，`CR NUL Y` 读成 `CR LF Y`。

### 选择源文件代码页

PFF 没有编码标记。`--pref-code-page` 默认为 ASCII 20127，也接受 932、936、949、950、1361、1252 和 65001。命令行接收 UTF-8 的 `--pref-subkey`。库调用方可用 `encode_native_preference_text` 和 `decode_native_preference_text` 做无损转换，CR 交由归档读写器处理。

[子键解析](../../../src/io/preferences/native_preference_encoding.cpp)先识别 CP932 的 `83 5C` 这类双字节字符，再按 `\` 或 `:` 分段。每个相对路径分量都须能按指定代码页无损往返。空分量、`.`、`..`、正斜杠和控制字符都会在创建目录前报错。

| 代码页 | 首字节范围，十六进制 | 尾字节范围，十六进制 |
| --- | --- | --- |
| 932 | 81–9F, E0–FC | 40–7E, 80–FC |
| 936 | 81–FE | 40–FE |
| 949 | 81–FE | 41–FE |
| 950 | 81–FE | 40–7E, A1–FE |
| 1361 | 81–D3, D8–DE, E0–F9 | 31–7E, 81–FE |

标签匹配区分大小写。首字节会与随后的任意非零字节组成一个字符。末尾孤立的首字节相当于结束符，因此在 932 和 936 下 `41 81` 与 `41` 相等。65001 按原始字节比较。需要检查 UTF-8 有效性时请调用文本转换函数。

## 保存失败后恢复

请显式调用 [`close()`](../../../src/io/preferences/native_preference_host.cpp)。写入器保留追加顺序和重复项，读取时连待写值也查不到。有待写记录时，关闭操作会先写入这些记录，再按文件顺序重新编码未被覆盖的旧标签，原样复制其数据。扫描旧文件遇空标签或非正长度即停。待写列表中的空标签会终止同名查找，其后的记录仍会写入。需要复制的旧数据若被截断则报错。

原子替换失败后，旧文件和写入器中的待写数据都保留。修正目标路径的问题后，在原写入器上重试 `close()`。析构会丢弃待写数据。每次关闭单独发布一个文件。例如 [LineSmooth](../../../src/io/preferences/line_smooth_tool_preferences.cpp) 先保存五个基础字段，再单独保存三个派生字段。第二次失败时，第一次的修改已经落盘。可对照[读取与重试测试](../../../tests/native_preference_host_contracts.cpp)和[工具示例](../../../tests/native_preference_owner_contracts.cpp)。
