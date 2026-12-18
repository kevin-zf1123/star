# 全局压力设置

`PressureSetting` 提供 Brush、Airbrush 采样前使用的共享应用压力曲线。它保存四个控制点槽、活动数量，以及独立的 256 字节 LUT。原生偏好加载根据活动点生成 LUT；外部压力文件导入则保留文件自带的 LUT。

```cpp
struct PressureControlPoint { std::int32_t x, y; };
struct PressureSetting {
    std::int32_t count;
    std::array<PressureControlPoint, 4> points;
    std::array<std::uint8_t, 256> table;
};
PressureSetting rebuild_pressure_setting(PressureSetting);
double remap_pressure(const PressureSetting&, double, PressureInputSource);
```

构造值为 count=2，四点依次为 `(0,0)`、`(255,255)`、`(0,0)`、`(0,0)`，LUT 为 identity。`rebuild_pressure_setting` 返回替换值，接受 2–4 个活动点，活动坐标限定为 0–255；保留输入顺序及 inactive 槽。失败不改变调用者的值。倒置端点和非单调内部 X 按原生分支顺序处理，不排序或钳制输入点。

## 原生偏好和外部文件

偏好 owner 为调用者显式 root 下的 `Data\PressureSetting`。`load_native_pressure_setting`、`save_native_pressure_setting` 使用 `NativePreferenceHost` 的显式编码和有序 Close 合并，默认代码页为 20127。接口不推定原版应用的 root 磁盘位置。

| 字段 | 原生 PFF 键 | Payload |
|---|---|---|
| 活动数量 | `CtrlCount` | BE i32 |
| 从 1 开始的活动槽 | `CtrlPoint%d1`、`CtrlPoint%d2` 等 | X、Y 两个 BE i32 |

键中的 `%d` 是字面内容：原版用 `"%s%d"` 格式化 base string `"CtrlPoint%d"`。对象只有四个槽，不是八个。

原生 Open 失败时，当前值及 LUT 全部保留。Open 成功后，首个 count 记录缺失或宽度不是 4 时保留当前 count，再按顺序读活动点。任一活动点缺失或宽度不是 8 时，四点、count、LUT 整组恢复构造默认值；后续重复记录不能修复首个宽度错误的记录。活动点全部读到后，保留 inactive 槽并重建 LUT。数量大于四在索引前拒绝；其他不在 2–4 内的数量到达重建时拒绝。因此，count=1 且活动点缺失时走默认重置，点存在时则到达非法数量检查。

偏好保存只写 count 及正数活动槽。raw PFF writer 允许 count≤0（只写 count）和 count=1（一个 raw POINT），但这些只是运输值，不是可执行曲线。count>4 在创建输出之前拒绝；坐标以 raw i32 保存。旧 inactive 点键和未知记录保持 unshadowed。原生保存只有一次 Close，不保存 LUT。独立 PFF codec 使用 bare label；原生 label framing 和合并见[偏好 host 合同](../native-preference-host-contract.md)。

外部压力文件没有 magic 或 version：

| Offset | 内容 |
|---|---|
| 0–31 | 四个 POINT，X/Y 为 LE i32 |
| 32–287 | 256 个 LUT 字节 |
| 288–291 | LE i32 count |

`decode_pressure_setting` 要求完整 292 字节前缀，忽略尾随字节，保留所有坐标、raw count 和 LUT，包括重建域之外的值。`encode_pressure_setting` 只写这个前缀，不重算 LUT。导入的自定义表会持续生效，直到显式重建或重新加载偏好。codec 返回新值，短文件不会部分覆盖 live setting。

## LUT 生成与采样

生成先初始化 identity LUT，再用首点 Y 填充首点 X 之前的索引。两点分支先求 binary64 斜率，将截距舍入并窄化为 signed16；随后对 `[first.x,last.x)` 的每个 `slope*x + intercept` 再舍入并窄化。只有大于 255 的值饱和，其余值取低 byte。最后从末点 X 到 255 填末点 Y。

舍入使用 `legacy_rt_double_to_int`，再将低 16 位解释为有符号数。它保留原生千分位量化、精确半数朝零，以及负数接近整数时的异常分支。例如 `(100,0)`、`(200,255)` 产生 binary64 斜率 2.55、截距输入 -254.999…；原生规则返回截距 -253，因此 LUT 的 100、101、150 项为 2、5、129。普通直线插值不能替代此行为。

三点或四点分支在 k=0…1023、t=k/1024 上执行 de Casteljau。每级各坐标按 `(1-t)*left + t*right` 分别进行 binary64 运算和存回，最终坐标按上述规则舍入、窄化。X 分支先防止相对于上一采样后退，再判断首末 X。每个采样只向该 X 写入 Y 低 byte，同 X 后写覆盖前写；未写索引保留初值，末端填充负责最后一个端点。

Tablet 采样接受有限的 [0,1] 压力：

```text
index = -trunc(binary64(-255.0 * pressure))
result = binary64(table[index] * double(bits=0x3f70101010101010))
```

采样直接消费已存 LUT，不依赖控制点元数据。identity 表下，0.5 对应索引 127，输出约 0.4980392156862745。Mouse 输入直接返回 1，不读 LUT，也不检查 raw pressure。未知输入来源和不安全 Tablet 样本拒绝，不重现原生越界访问。

`PressureInputSource` 选择的是路径，不能仅凭坐标的物理来源判断。两个已检查 Win32 宿主的 Wintab collector 内部 GetCursorPos 回退产生 raw pressure 1，仍通过全局 LUT。复现该路径的适配层使用 `remap_pressure(setting, 1.0, PressureInputSource::Tablet)`；`PressureInputSource::Mouse` 对应独立的外层鼠标绕过。共用压力分析记录原版区别；本契约没有新增 legacy Wintab collector 实现。

## 光栅笔画 consumer

`RasterStrokeSession` 保留原有接受 remapped pressure 的方法。新增 `begin_raw_pressure`、`append_raw_pressure`、`repeat_raw_pressure`、`finish_raw_pressure`，接收原始压力、`const PressureSetting&`、显式 `PressureInputSource` 和可选 stop token；repeat 还接收经过的毫秒数。每次调用使用本次提供的表，再调用既有笔画方法，不隐式冻结整段曲线。

映射失败返回 unhandled/error，并保留先前已接受的笔画状态。几何、宽度/透明度压力开关、stationary repeat、取消和像素转移仍由既有笔画实现负责。Release 在任一压力开关开启时仍用 literal 0，否则用 1。测试连接真实 Brush/Airbrush raster、Document 内容历史及 CEL 保存重开，不从共享 API 推定其他工具的原生压力绑定。

## 全局编辑器与 Canvas 接线

`EDIT_PRESSURESETTING` 在没有打开文档时也可用。对话框直接编辑应用共享值：单击空白曲线区增加点，最多四个；拖动调整，将内部点拖出扩展边界后释放可删除。首末端点的 X 互相约束，内部点拖动时保留顺序。插入/删除按 X 排列活动点，每次编辑重建 LUT。重置恢复构造值；关闭编辑器保留 live 编辑并保存 native 偏好叶。

导入读取 292 字节前缀并保留输入 LUT。GUI 在替换 live 值前验证 count 和活动坐标，raw 外部 codec 仍保留更宽运输域。导出原子写出已存点与表。Qt 预览显示实际 256 项 LUT 和控制柄；这是现代显示选择，不是原版 40 段控制曲线预览。

`MainWindow` 创建的 Canvas 共享同一设置。Brush/Airbrush 的每个 tablet Down/Move/repeat/Up 在既有光栅会话处理前消费当前 LUT；mouse 无视该表并使用 literal 1。Pencil/Eraser 保留独立压力路径。导入的自定义表保持 live，直到编辑曲线或重新加载 native 偏好。应用根目录、编码和 QSettings 兼容适配见[应用偏好合同](application-preferences-contract.zh.md)。

## Headless 命令

```sh
# 创建曲线并检查量化样本，不访问设备。
paintman_process - curve.bin pressure-setting \
  --point 0 0 --point 32 255 --point 255 80 \
  --sample 0.5 --dump-table

# 将活动点保存到原生偏好叶。
paintman_process curve.bin preferences pressure-setting \
  --output-kind native --pref-code-page 1252

# 加载偏好、重建 LUT，只采样而不写文件。
paintman_process preferences - pressure-setting \
  --input-kind native --pref-code-page 1252 --sample 0.5
```

`--input-kind` 接受 `file`（默认）、`pff`、`native`；`--output-kind` 还接受 `none`。输入 `-` 从默认值开始；输出 `-` 要求 `none`，也是该输出的默认值，普通输出路径默认写 `file`。PFF 输出保留 PFF 输入的 unshadowed 记录；native 输出合并目标现有叶，不复制输入偏好树。

重复 `--point x y` 替换活动点序列并触发重建，未覆盖的 inactive 槽保持不变。`--rebuild` 显式重算导入表。最多 1024 个 `--sample` 在全部编辑之后映射；`--input-source tablet|mouse` 选择分支，CLI 样本数值必须有限。`--dump-table` 在 JSON 中输出 256 字节表。`--pref-code-page` 只用于 native 输入或输出。解析、重建和采样均在输出发布之前完成；文件输出使用原子写 helper，外部文件只读固定前缀，PFF 输入按偏好归档的字段宽度和可寻址字节范围检查。

## 证据与边界

[验证索引](verification.zh.md)列出笔压曲线、数位板输入和手势回放的独立检查。

原版为 PaintMan 6.6.0.0 x86。静态锚点包括构造 `60B7F0`、偏好读写 `60B8A0`/`60B9C0`、路径拼接 `417410`、LUT builder `60AEB0`、插值 `60AC60`、外部导入导出 `60B2A0`/`60B3A0`、样本映射 `60B0F0` 和 Mouse fallback `534E10`。RCRegKey POINT 位于 `1053DFC0`/`1053D780`、`1053CEE0`，RCArchiveMem flags 为 `0xA`；外部文件 flags 6/5 没有交换位。`rtDouble2Short` 与 `rtDouble2Int` 同入口 `1100EED0`。默认 startup 经 `759CA2`/`759E8C` 和 `_controlfp(0x10000,0x30000)` 设置 PC53，数值实现用 binary64 barrier 对应该 profile。

活动数量、坐标和样本限制、原子错误、显式 root/输入来源属于重建安全策略。raw 异常数据可运输不代表原版能安全使用。编辑器遵循静态入口/交互锚点 `422F30`、`6C8C10`、`6C8CD0`、`60C890`、`60C780`、`60C810`。实体数位笔/鼠标、Windows 执行及原版任意 FPU 状态改动仍未验收。证据为保存的 ASM/PE 分析、独立有理数 LUT 预期和本地 core/CLI/Qt offscreen 检查，不代表原版 runtime 验证。
