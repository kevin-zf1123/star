# STAR 设置与原生偏好

[English](../../reference/preferences.md) · [文档索引](../README.zh.md)

要调整自己的工作环境，请打开 STAR 设置窗口。要读写 PaintMan 偏好目录，请把 `PrefInfo` 和 `Tool` 的**上一级目录**传给 `retas_core` 或 `paintman_process`。每个工具命令只写一个 `pref.pff` 文件。

## 只在本次启动中使用设置

改完设置离开页面时，可以放弃修改、仅本次使用或保存退出。保存其他页面时，STAR 会保留临时设置所在页面上次存盘的值。设置文件不可用时，需要该文件的页面会禁用保存。写入失败后提示框仍在，可以重试。

[STAR 启动参数](../../../src/studio/app/main.cpp)中的 `--settings file` 可指定 JSON 文件，`--history N` 可单独设置历史深度。[设置读写代码](../../../src/studio/app/settings.cpp)默认在以下目录下使用 `STAR/settings.json`。Windows 使用 `%APPDATA%`，macOS 使用 `~/Library/Application Support`，Linux 优先使用绝对路径 `$XDG_CONFIG_HOME`，否则使用 `~/.config`。各选项的处理见[退出提示框](../../../src/studio/app/settings_exit.cpp)。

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
