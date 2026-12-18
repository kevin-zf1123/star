# CutFolder 模型路径

英文权威：[CutFolder model paths](../cut-folder-model-path-contract.md)。

```cpp
struct CutFolderModelPath {
    Bytes image_path;
    std::int32_t relative_path_flag;
};
std::string load_cut_folder_model_path(
    std::string_view root, std::span<const std::uint8_t> wire_path,
    std::int32_t relative_path_flag, std::stop_token stop = {});
CutFolderModelPath save_cut_folder_model_path(
    std::string_view root, std::string_view bound_path,
    std::stop_token stop = {});
```

这些函数按恢复出的原版 ASCII 路径算术转换模型的 archive path/flag。字符串表示 Win32 拼写，独立于宿主操作系统。调用方提供 root 与可用 binding path；空 binding 保存为空 path、flag0。函数持有结果，无共享可变状态，不访问文件系统或图片。

## 加载引用

加载先执行 native ASCII RCArchive 字符串读取，包括 C-prefix 和 CR 行为；结果为空时立即返回。Flag0 复制该 runtime path；其他任意 signed flag 均执行冒号转换，再相对给定 root 执行 `RemakePath`。

冒号转换将每个冒号改为反斜杠，但索引1处的冒号在下一字节也是冒号时保留。因此 `C::foo` 变为 `C:\foo`，`C:foo` 则变为 `C\foo`，随后追加到 root。转换后 byte1为 `:` 或开头为两个反斜杠的路径跳过 root 拼接。

需要拼接时，`RemakePath` 将 root 保存的原拼写复制为工作路径；只有分隔符的引用因此保留 root 末尾的反斜杠。每个开头 `..\` 通过恢复出的 `GetFolderPath` 规则取上一层；非空组件先移除 base 末尾的反斜杠，再用一个分隔符追加，空组件无效果。内部 `.` 和 `..` 组件原样保留，不执行一般路径规范化。

Root 为 `C:\CUT\sub` 时，独立静态示例如下：

| Wire path | Flag | Runtime path |
| --- | --- | --- |
| `C::foo` | 0 | `C::foo` |
| `C::foo` | 1 | `C:\foo` |
| `C:foo` | 1 | `C:\CUT\sub\C\foo` |
| `..:leaf` | -7 | `C:\CUT\leaf` |
| `a:..:b` | 1 | `C:\CUT\sub\a\..\b` |
| `:a::b:` | 1 | `C:\CUT\sub\a\b` |

## 保存引用

保存取各输入的首 NUL 前缀，再取得保存的 full-path 拼写。该操作删除普通非根路径末尾的反斜杠，不调用宿主 absolute-path 或 canonicalization 函数。

原版 gate 在完整 target 拼写的任意字节位置搜索 root，比较不区分大小写。未命中保存 target、flag0；命中则调用 `MakeRelativePath`，将其结果的全部反斜杠转为冒号，并保存 flag1。调用方忽略原版 helper 的成功结果，因此绝对回退路径同样得到 flag1。

`MakeRelativePath` 删除两输入末尾的反斜杠，首字节比较区分大小写，不同则返回完整 target。普通 drive path 从索引3继续不区分大小写比较；完全相同得到空引用，从分隔符开始的 child 返回后缀。其他情况统计 base 剩余分隔符，在 target 后缀前添加 `..\` 组件；base 在 target 组件内部结束时仍计一个 parent。普通 UNC path 先确认 server 相同，再比较剩余部分。

| Root | Bound path | Wire path | Flag |
| --- | --- | --- | --- |
| `C:\Root` | empty | empty | 0 |
| `C:\Root` | `C:\Root` | empty | 1 |
| `C:\Root` | `C:\Root\a.bmp` | `a.bmp` | 1 |
| `C:\Root` | `C:\Rooted\a.bmp` | `..:Rooted:a.bmp` | 1 |
| `C:\Root` | `c:\root\a.bmp` | `c::root:a.bmp` | 1 |
| `C:\Root` | `D:\Other\a.bmp` | `D:\Other\a.bmp` | 0 |
| `C:\Root` | `D:\Else\C:\Rooted` | `D::Else:C::Rooted` | 1 |

这些是字符串变换。Substring gate 不证明包含关系、不授权访问，也不证明路径存在；Shell binding 与宿主文件系统属于其他 owner。

## CLI 与发布

```sh
paintman_process cut.mn6 - mn6-model-paths --model-root 'C:\CUT'
paintman_process cut.mn6 output.mn6 mn6-model-repath \
  --model-root 'C:\CUT' \
  --model-bound-path 0 'C:\CUT\models\reference.bmp' \
  --model-bound-path 1 ''
```

`mn6-model-paths` 加载普通 CT06 文件，完整准备所有模型路径后输出 JSON。`mn6-model-repath` 在私有 archive 候选上执行显式 index/path actions；同一 index 重复操作取最后的值。空 binding 写空 path、flag0；任一 action 失败保留已有 output，成功发布使用共享原子文件 writer。

Repath 只替换指定模型的 path/flag，其余 raw 字段、浮点位、字符串及 suffix 遵循 [MN6 transport 合同](mn6-archive-contract.zh.md)原样保留；它不执行完整 native archive 投影，也不从图片绑定重新生成模型状态。

## 边界与依据

投影前输入字节串最多65535字节。可达 runtime path 最多259个 printable ASCII字节，使用反斜杠分隔符；路径组件最多255字节，拒绝正斜杠与控制字节。投影检查累计工作量是否溢出。取消在发布结果或文件前拒绝。

相对计算接纳普通非根 drive path 和普通 UNC server/share path。原版 helper 删除 drive root 的末尾分隔符后，从索引3比较会进入未初始化缓冲域，本实现拒绝该域。保存时，末尾带反斜杠的 UNC 拼写因旧版导入 root 分类不在 profile 内而拒绝；load 保留原工作 root，也可原样通过绝对引用，含末尾分隔符。Device/Shell/DBCS 行为及宿主路径解析独立于本有界算术。

保存的 PaintMan6.6.0.0 x86 ASM `4C7220`（322945–323164）给出模型 load/save 路径分支；rcwCmn ASM 给出冒号转换58961–59074、末尾分隔符删除59080–59158、父目录60495–60547、保存的 full path60691–60737、相对路径61604–62034、append62493–62595及remake64862–65086。Helper 参数顺序为 output/root/image，绝对回退值为 image path。`paintman_cut_folder_model_path_contracts` 覆盖独立路径字面量、大小写/分隔符边界、size/cancellation和实际CT06 CLI发布。

[模型缩略图后端](model-thumbnail-contract.zh.md)提供 FF07/CEL preview 读取、生成及显式发布。[已有根 loader](cut-folder-root-load-contract.zh.md)将路径算术接入 MN6 优先准入、类别投影、portable image binding 和源图 thumbnail 自动发布。[持久子目录](cut-folder-children-contract.zh.md)保留 CF06 owner，[根引用 manager](cut-folder-root-manager-contract.zh.md)共享加载的根。Catalog 执行和 runtime Shell/alias provider 属于独立能力。证据来自原版静态 ASM 和重建 headless 行为；未执行原版、Windows、UI、鼠标或真实数位笔验证。
