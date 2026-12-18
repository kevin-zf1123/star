# 加载已有 CutFolder 根

英文权威：[Loading existing CutFolder roots](../cut-folder-root-load-contract.md)。

```cpp
struct CutFolderModelLocation {
    std::string native_path;
    std::filesystem::path host_path;
};
struct CutFolderRootLoadSettings {
    std::array<Bytes, 9> category_names;
    std::string model_root;
    std::vector<CutFolderModelLocation> model_locations;
    std::vector<std::string> image_extensions;
    NativePreferenceEncoding metadata_encoding{};
};
struct CutFolderModelBinding {
    std::string native_path;
    std::filesystem::path host_path;
    bool image{}, layered{}, generated{}, write_suppressed{};
    std::optional<ModelThumbnail> thumbnail;
};
struct CutFolderModelFailure { std::size_t source_index; std::string error; };
struct CutFolderAdmission {
    std::uint16_t kind;
    std::filesystem::path selected_path;
    std::string error;
};

CutFolderRoot CutFolderRoot::load(const std::filesystem::path& metadata,
    const CutFolderRootLoadSettings&, std::stop_token stop = {});
CutFolderRoot CutFolderRoot::load(const std::filesystem::path& metadata,
    const CutFolderRootLoadSettings&, CelFolderBudget&,
    std::stop_token stop = {});
CutFolderAdmission admit_cut_folder_root(const std::filesystem::path& directory,
    const CutFolderRootLoadSettings&, std::stop_token stop = {});
CutFolderAdmission admit_cut_folder_root(const std::filesystem::path& directory,
    const CutFolderRootLoadSettings&, CelFolderBudget&,
    std::stop_token stop = {});
```

加载构造新的 `CutFolderRoot`，持有路径、投影后的 MN6 元数据、模型绑定和失败诊断。`archive()`、`model_bindings()`、`model_failures()` 返回生命周期与 owner 一致的 const 引用。调用期间借用 settings，在访问模型前冻结。操作在调用线程执行；调用方负责同步 settings、owner、文件和共享 budget。Move、Save、Close 和析构遵循[根所有权合同](cut-folder-root-contract.zh.md)。

Load 和 admission 可以生成缺失的模型缩略图，并原子写回源图片。后续模型或根操作失败、取消时，已经发布的源图修改保留。加载后 owner 为 clean，MN6/MNG 元数据由显式 Save 或 dirty Close 发布。

## 元数据选择与准入

只有不区分大小写的 `.mng` 扩展名选择管理文件加载；其他扩展名均按严格 [CT06 档案](mn6-archive-contract.zh.md)读取。提供的元数据必须是普通文件；其绝对父目录成为 `directory()`。

目录准入按宿主发现顺序扫描直接可见普通文件，分别保留最后一个 MN6 和 MNG。MN6 优先，执行包含模型源图副作用的完整临时加载，返回其原始 uint16 kind，包括 GUI kind1/2 gate 之外的值。普通加载失败返回 kind0、选中的 MN6 路径和 error，不回退 MNG；资源耗尽和取消以异常传播。只有 MNG 时直接返回 kind2 和路径，不解析内容。没有候选时返回 kind0 和空路径。

Windows 依据 hidden attribute；macOS 还检查 `UF_HIDDEN`，portable host 排除 dot name。发现顺序使用宿主 iterator，不保证跨平台一致。

MN6 kind 不等于1时，loader 绑定元数据父目录中的第一个可见普通 MNG，只检查扩展名和可见性，不匹配 stem、不解析内容。Kind1 的 management path 为空。MNG 加载将该文件绑定为 management，同 stem 的 `.mn6` 绑定为 archive，不读取或创建后者。

## Runtime 元数据投影

MN6 加载保留已知 scalar，包括 RootInfo `field_34`，字符串经过 native RCArchive reader，采用首 NUL 前缀及恢复出的 CR 行为。例如 `A CR B` 变为 `A CR LF`。未知嵌套 suffix 和文件 tail 丢弃；runtime archive version 为0100。

`metadata_encoding` 默认使用码页 20127，校验 RootInfo 文本、工序负责人、检查姓名及备注，以及模型标题、负责人和说明。GUI 对这些字段使用 CP936。模型路径与工序资源标签采用 ASCII。MNG 标签 5–8 携带根的编码文本。保存、关闭及 SWF 包克隆均保留载入时的编码。

每个 Length 复制 value；unit 为 `0xfffffffe` 时保留新 constructor 的 unit；reference DPI 仅在 ordered 大于零时替换 constructor 的144。随后独立读取 main DPI。所有 category/child 字符串均投影；kind0–8 再用对应的显式资源标签替换 name，其他 kind 保留投影后的 wire name。资源标签直接使用 ASCII C-prefix，不执行 RCArchive 换行展开。

每个 framing 有效的模型获得投影后的字符串以及解析、绑定后的图片路径。Thumbnail 读取或源图发布失败的模型被省略，`model_failures()` 记录其原始零基 index。保留的 metadata 与 binding 数组顺序、长度一致；`selected_model` 保持 wire 值，即使模型省略后也不夹紧。严格 archive framing 错误在绑定前拒绝整次加载；这是现代 transport 边界，不模拟任意坏 native section 的恢复。

获准的空 pencil collection 补为一个空组，全部正 group count 均保留。存储的 canvas 尺寸忽略，采用640×480；stroke suffix 丢弃，live point 保留 signed integer。Save 准备私有 wire copy：全部 x/y 按 signed 比较均 `<=65535` 时选择 width2，并写每个坐标的低16位，包含负值；否则选择 signed width4。Live point 数值保持不变。

### MNG paper 与字段

管理文件加载采用严格 [MNG 信息投影](management-file-contract.zh.md)，要求 numeric tags1–4 和 strings5–8。原版缺失 tag helper 可能保留复用 buffer 或未初始化 numeric local；本 API 拒绝该域。

令 W/H/D 为 tags1/2/3。新 profile2 paper 的 `(value, unit, reference DPI)` 如下：

| Length indices | Values | Unit | Reference DPI |
| --- | --- | --- | --- |
| 0 / 1 | 720 / 540 | 0 | 144 |
| 2 / 3 | 0 / 0 | 0 | 144 |
| 4 / 5 | W / H | 0 | D 为正时用 D，否则144 |
| 6–9 | 0 / 0 / 0 / 0 | 1 | 144 |
| 10–13 | 2.2 / 1.65 / 2.2 / 1.65 | 1 | 144 |
| 14 / 15 | 720 / 540 | 0 | 144 |

Scale100、frame mode1、flags0、main DPI 为 D、dialog DPI144。Root kind2、`field_34` 为24、`field_38` 为 tag4、`field_54` 为0。Text04/10/1c/28 按顺序取 tags5/6/8/7 的所选元数据编码的直接 C-prefix；paper name 和 text48 为空。根含九个资源标签 category、一个空 pencil group，model 数组为空。

## 模型路径与图片绑定

`model_root` 提供[模型路径算术](cut-folder-model-path-contract.zh.md)使用的 Win32 ASCII 拼写。Portable host 将此 root 映射到元数据父目录，再追加解析后的反斜杠组件；Windows 默认 host path 为解析后的 native 拼写。这些是文件系统 adapter，真实 Shell object 与 alias resolution 独立于此 API。

`model_locations` 每项覆盖一个完整 resolved native path。Key 按 ASCII 不区分大小写，首项生效并提供保留的 native 拼写。空 host path 显式令 binding 不可用，优先于后续项和默认 root 映射；目标缺失也会清空可用路径。普通目录或未注册文件保留可用路径；直接 symlink 和特殊文件拒绝该模型。映射执行路径转换，不是包含关系检查；保留的 `.`/`..` 组件按普通宿主文件系统语义解释。

`image_extensions` 显式提供无点的 class1/flag0x10 registry 扩展名。分类比较 native extension，不逐个探测 decoder。CEL/DGA 使用专门的 header/layer-family probe；TSF 不进入 image gate。注册的 generic 文件若大于0xA08，且 EOF directory 首五字节为 `RETAS`、任一 slot id 为0xFF06，则置 `layered`；该 presence probe 忽略 offset、length 和 key prefix。CEL/DGA 的 family0x10040000 置 `layered`，可在后续 layer body 解析前返回。

绑定按以下顺序调用[缩略图后端](model-thumbnail-contract.zh.md)：

1. 分类或文件读取失败，保留 nonimage binding 和可用路径。
2. Image binding 先读 generic FF07 或 CEL/DGA 首个 preview key1。Thumbnail 读取错误省略该模型；CEL/DGA 缺少 key1 则保留 image binding，thumbnail 为空。
3. Generic image 没有受支持 thumbnail 时，尝试注册的 core source decoder 及 native fit/sampling。普通生成失败保留模型和路径，清除 `image`、`layered`。
4. 生成成功置 `generated` 并保留 thumbnail。源图只读或结果零尺寸时置 `write_suppressed`；其他情况通过严格共享 resource writer 原子发布 FF07。发布失败省略模型。

Length/resource 错误与 allocation failure 中止整次根操作，不转为逐模型诊断；取消也中止。源图 thumbnail 写入与 MN6 dirty 状态独立。

Save 通过路径算术序列化各保留模型的可用 native binding；空 binding 写空 path 和 flag0，可用 binding 按该合同变为 relative 或 absolute。全部 category/child/model text 使用 native writer 编码；primary MN6 和 companion MNG 采用根 owner 的顺序原子发布及只读行为。

## 边界与 CLI

MN6 和 MNG 数据、模型文件、设置投影、暂存与缩略图计算共用累计存储和工作量计数。`CelFolderBudget&` 重载在准入和嵌套临时加载时使用调用方的计数，失败后保留消耗。处理期间和返回所有者之前检查取消。参见[资源计量](resource-accounting-contract.zh.md)。

资源标签最多保存 65,535 个 ASCII 字节。前缀查找最多检查 65,536 字节，遇到 NUL 即可排除任意长的不可达后缀。位置、扩展名数组及目录访问次数使用有符号计数。扩展名须为非空可打印 ASCII，且不得包含点号、正反斜杠或冒号。主机路径使用文件系统限制，[原生模型路径](cut-folder-model-path-contract.zh.md)另有编码和长度规则。

```sh
paintman_process /work/CUT/cut.mn6 - cut-root-load \
  --model-root 'C:\CUT' --cf6-image-extension tga \
  --model-location 'E:\first.tga' /work/reference/first.tga \
  --model-location 'E:\second.tga' /work/reference/second.tga \
  --mn6-label-hex 4c4f --mn6-label-hex 4b4559 --mn6-label-hex 494e42 \
  --mn6-label-hex 53504543 --mn6-label-hex 5041494e54 --mn6-label-hex 4658 \
  --mn6-label-hex 4247 --mn6-label-hex 434845434b --mn6-label-hex 43414d
```

`cut-root-load`、`cut-root-save`、`cut-root-admit` 要求 output 为 `-`、显式 `--model-root` 及九个依序 `--mn6-label-hex`。Load/save 输入为元数据文件，admit 输入为目录。三者都支持重复 `--model-location native-path host-path` 和 `--cf6-image-extension ext`；空 shell argument 表示不可用 host 映射。Save 先加载，再显式保存绑定元数据。Output `-` 选择 JSON，不抑制源图或元数据副作用。

Load/save JSON 包含投影后的 archive、绑定的元数据路径、dirty/suppression 状态、model binding flag/thumbnail 尺寸及原始 index 失败诊断。Admission 返回 kind、selected path、普通 load error；调用方通过 error 与 selected path 区分成功 kind0 和错误。

## 依据与所有权边界

PaintMan6.6.0.0 x86 保存 ASM `4CC610`（331795–331992）提供 admission；`4CBAB0`（330724–331730）提供已有根 load 和 MNG profile2。类别投影来自 `4C7D50/4C55A0`，条件 Length 读取来自 rcwCmn ASM73750–73779。`4C7220/4C70E0/4A7E50/4A8840/4A9770` 提供模型字段、分类和失败层级；`607960/607E60` 提供 FF06 presence probe，`43B6F0` 提供 CEL layer probe，`4C6A40` 提供 companion 搜索；`4FFA60`（417170–417349）提供 native 坐标宽度规则。`paintman_cut_folder_root_load_contracts` 检查独立字段/profile 期望、源图写回、坏模型省略、真实 CLI 映射、资源边界和取消。

[Raw archive codec](mn6-archive-contract.zh.md)、[新根创建](cut-folder-root-contract.zh.md)、[CelFolder children](cel-folder-contract.zh.md)、[MNG catalog](mng-catalog-contract.zh.md) 保持各自合同。此 loader 构造新的 owner；[根引用 manager](cut-folder-root-manager-contract.zh.md)在 acquire 之间共享它，[持久子目录](cut-folder-children-contract.zh.md)保留展开的 CF06 owner。Catalog 文件执行、runtime Shell/alias provider 和外部 image plugin 属于独立能力。证据来自原版静态 ASM 和重建 headless 行为，不覆盖原版执行、Windows、UI、鼠标或真实数位笔。
