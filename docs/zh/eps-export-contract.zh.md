# EPS 导出合同

英文权威：[EPS export contract](../eps-export-contract.md)。本镜像对应同一实现、静态依据和验证边界。

## 选择与页面

`can_export_eps`、`encode_eps` 及实际 `eps-export` CLI补齐GAP-F03/N17的非UI EPS输出。依据为PaintMan 6.6.0.0 x86静态ASM及原版后端合同。

按存储顺序取首个可见、family精确为Line `0x22100000`或Paint `0x21200000`的根层。query不检查边界；Vert-Line244、Select208、Temp和raster根排除。首个合格根为空页时不改选后续根。current、marks、busy、opacity、文档选区、纸张/相机和owner XY不参与选取或坐标平移。

可见的四个Pure/Vert Line alias按其LC引用列表合并正面积已存LC框；可见的两个Paint alias按Face引用列表合并其Region已存outer框，不看Face flags。holes不扩大页面，空LC和inactive Face也可能建立页面。其他child family不输出。

仅把负left/top移到0，right/bottom加相反位移，DWORD运算显式回绕。归一化后退化则返回空字节，不创建或替换文件，不尝试后续根。scale为`72/(16*owner DPI)`。整数Vertex先执行`wrap_i32(shiftX+x)`及`wrap_i32(((bottom-shiftY)-y)+top)`再乘scale；浮点control分别按`(shiftX+x)*scale`、`((bottom-(shiftY+y))+top)*scale`计算，二者不合并成提前求和的double原点。

## 路径、颜色与宽度

child、LC/Face、member、hole及SC列表均保持物理顺序。每个LC/Loop只发一个moveto；后续MC即使不连续也不加moveto。selector非零（含负数）正向遍历，0反向；仅`MC.flags&1`选择lineto或curveto。不消费端点装饰，不要求renderer的简单/闭合几何证书。

quadratic转cubic逐分量先作DWORD的`A+2*Q`、`B+2*Q`回绕，再乘存储的binary64三分之一（bits `0x3fd5555555555555`）；反向交换两control。不是先转double无界相加再除3。

非空LC发完整WORD RGB（乘倒数bits `0x3ef0001000100010`）、宽度与路径，忽略alpha。只看首MC的fixed bit2：fixed直接取LC Float32半宽；否则按每个member、SC和原始Scale occurrence顺序求和，先乘LC半宽再除node count，随后加倍并乘scale。后续MC的flags、selector、Scale parameter和CrossPoint不影响平均。每条LC均发`stroke\n\n`；空LC跳过RGB/宽度/path。

Face只测bit0；为真时先发RGB，outer非空才发其path/closepath并继续逐个发非空hole。outer空时跳过全部holes。每个Face均发`fill\n\n`，通常flags2/4只发空fill。载入codec先把color归零，仅low nibble1读Color64，因此已载入的odd unknown flags可能按bit0以黑色输出；这不是EPS改色规则，也不代表任意原生活对象的union旧值。

输出为LF、`%!PS-Adobe-3.0 EPSF-3.0`、原版单百分号`%Creator: PaintMan`、四数`%%BoundingBox`及结尾`%%EOF\n`，数值固定三位小数。不发newpath、showpage、alpha、gradient、texture、raster、clipping或额外线样式。fill是普通非零绕组规则，holes方向保持存储值。

## API、CLI与现代安全策略

公开API为`can_export_eps(const DocumentData&) noexcept`及`encode_eps(const DocumentData&, std::stop_token={})`。后者返回Bytes，空Bytes表示不生成文件。

```sh
build/macos-arm64/paintman_process input.cel output.eps eps-export
build/macos-arm64/paintman_process input.dga output.EPS eps-export
```

CLI无选项，输出扩展名须为大小写不敏感的`.eps`；JSON含operation/generated/bytes。空生成返回成功及`generated:false`，既有文件和不存在的目标均不变。input/output同文件（含hardlink）拒绝。完整字节生成后经现有atomic writer发布；失败保留旧输出。原版Windows直接截断最终路径，原子替换是明确的重建安全策略。

编码不改变源文档字节、preview、cache、path、dirty、选区或Undo/Redo。这是const-data encoder，不是UI/session/save dialog；编码期间并发修改源不在所有权合同内。

EPS 导出检查输入区段、子平面、活动记录以及几何、边界和子平面引用的出现次数。输出分段大小和累计工作量必须可以表示。借用framing扫描先于owning decode，稀疏H不分配空洞；材质叶保持raw，不渲染或展开。typed decoder核验整档，已知隐藏vector sibling也检查framing与直接child LC/Face ownership；不能称为原版query门。坏的已消费引用、首MC无SC、非有限输出、非正/非有限DPI或退化scale、variable width无node、取消或超预算均抛异常，不发布输出。原版零node宽度直接除0，不能称为正常false。

格式化用locale独立的to_chars，并在重建运算边界取binary64；原版有x87中间值和全局CRT格式化，不承诺halfway、宽精度或非C locale逐字节一致。未执行PostScript解释器、原版、UI、Windows、笔、鼠标或设备验证。EPS QAction/dialog、SWF和Score sidecar仍独立；CEL/DGA/PFF与既有public类型布局不变。

## 依据与验证

ASM锚点：selector/query1054996–1055083；bounds/rebase1055092–1055234；transform1054268–1054331；path1054623–1054990；cubic658596–658626；width674350–674411；LC writer1055253–1055375；Face writer1055381–1055500；no-file1055700–1055719；scale/header/body/EOF1055806–1055936；Face载入归零及颜色读取668878–668896、668980–668985。这些是静态事实，不是原版runtime输出。

core与实际CLI用独立整文件字节literal覆盖线性/quadratic、正反/负selector、fixed与raw平均宽度、已消费/未消费NULL端点、重复成员、control等于endpoint、DWORD回绕、负/正原点框、六alias、inactive/空记录、holes和odd loaded flags；mixed child和逆序Face/child核对物理顺序。另查首根/no-file、源/history不变、取消、owning前record/reference/wire拒绝、有界展开、输出失败保护与同文件拒绝。期望不由exporter或renderer生成。命令与最终运行结果见英文合同。

2026-10-24，macOS arm64命名目标构建成功，两项focused suite通过：core855项（0.20秒）、实际CLI1356项（5.30秒），共5.51秒。独立代码/静态合同审核关闭wire初值上限及已消费端点两项finding，保留分配哨兵与完整字节oracle；本合同、英文版和受影响file-workflow英中配对的本地链接均可解析。未执行原版runtime、UI、Windows、笔、鼠标、PostScript解释器或设备验证。
