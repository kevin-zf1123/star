# STAR 工作流验证

[English](../verification.md) · [构建与运行](../../README.md) · [文档索引](README.zh.md)

根据要验证的行为选择测试。工作台测试需要启用 `RETAS_BUILD_STUDIO=ON` 和 `PAINTMAN_BUILD_TESTS=ON`。以下示例使用 `build/studio` 中的单配置构建。

## 作画文件

[整卡检查程序](../../tests/studio/cut_check.cpp)读取一张卡，在独立的工程中编辑画张，重开文件后比较结果。第一个参数是渲染工作进程的路径。请按原卡文件名与张号的编码选择代码页。

```sh
cmake --build build/studio --target retas_cut_check
build/studio/retas_cut_check build/studio/retas_render_worker brush "$CUT" 932 --tablet
```

画笔检查比较有序曲线、实际线宽和叠加纸张背景前的像素。两边使用同一个渲染器。和其他应用比较时，还需在相同的源文件、图层状态、数位笔事件、缩放及抗锯齿设置下获取对方的输出。

## 选择定向测试

| 行为 | 程序和测试代码 |
| --- | --- |
| 导入 SUT 当前预设、笔压曲线、双笔刷和内嵌的单色、灰度、RGB 素材 | [retas_studio_sut](../../tests/studio/sut.cpp) |
| 画稿历史占用、逐字节重放及撤销后分支编辑 | [retas_studio_drawing_history](../../tests/studio/drawing_history.cpp) |
| 建卡、压缩图块传输与并发读取、切张、撤销和重开 | [retas_studio_project](../../tests/studio/project.cpp) |
| 可编辑笔迹、笔压、材质效果和 DGA 附属数据 | [retas_studio_ink](../../tests/studio/ink.cpp) |
| 平面存储、采样坐标、最近点权重与穷举对照、取消计算 | [retas_studio_pixels](../../tests/studio/pixels.cpp) |
| 旋转笔尖覆盖、响应曲线合成、缓存重建和重载 | [retas_studio_brush_cache](../../tests/studio/brush_cache.cpp) |
| 更换输入输出、保留快捷键、翻张和恢复透光台 | [retas_studio_workbench](../../tests/studio/workbench.cpp) |
| 圈涂、渐变色标、等高线选色、选区、尺规、参考层防溢出、多层擦除和液化 | [retas_studio_processing](../../tests/studio/processing.cpp) |
| 蒙版、不透明度锁定、网点浓度、跨图块的点阵位置、组混合和颜色标签 | [retas_studio_appearance](../../tests/studio/appearance.cpp) |
| 用独立采样点核对矢量变形 | [retas_studio_warp_curve](../../tests/studio/warp_curve.cpp) |
| 分层图片和可编辑的动画工程导入 | [retas_studio_layered](../../tests/studio/layered.cpp) |
| Bézier 曲段、弧长和橡皮模式 | [retas_studio_brush](../../tests/studio/brush.cpp) |
| 笔输入队列、橡皮接触、线修正、撤销后的索引、选区变化和填充手势 | [retas_studio_gesture](../../tests/studio/gesture.cpp) |
| ZIP 文件名编码、外层目录、编辑保存与 CF06 登记 | [retas_studio_package](../../tests/studio/package.cpp) |
| 律表扫描件、独立翻页缩放、工程缩略图和图库文件夹 | [retas_studio_workbench](../../tests/studio/workbench.cpp) |
| 播放范围、演出标记、面板及快捷键分派 | [retas_studio_workbench](../../tests/studio/workbench.cpp) |
| 原生对白记录、摄影指示和 ATS 分工 | [retas_studio_production](../../tests/studio/production.cpp) |
| 源文件偏移、声音时序与工程打包 | [retas_studio_media](../../tests/studio/media.cpp) |
| 媒体定位和 CLIP 存储画面读取 | [retas_studio_decoder](../../tests/studio/decoder.cpp) |
| CPU 和 GPU 曝光像素、透明画面缩小及整卡帧段 | 构建了计算着色器时可用 [retas_studio_compute](../../tests/studio/exposure_gpu.cpp) |
| RGB、Lab、CMYK、配置保存与多工程显示转换 | [retas_studio_colors](../../tests/studio/colors.cpp) |
| 打印布局、像素内容及 PDF 对象引用 | [retas_studio_print](../../tests/studio/print.cpp) |
| 独立画张历史和工作恢复 | [retas_studio_session](../../tests/studio/session.cpp) |
| 缓存驻留和淘汰 | [retas_studio_cache](../../tests/studio/cache.cpp) |
| 插件进程寿命和授权 | [retas_studio_plugins](../../tests/studio/plugins.cpp) |

```sh
cmake --build build/studio --target retas_studio_ink retas_studio_gesture
ctest --test-dir build/studio --output-on-failure -R '^retas_studio_(ink|gesture)$'
```

[测试注册文件](../../tests/studio.cmake)会传入配套进程和插件路径。直接运行笔迹测试程序时，可把个人笔刷库作为唯一参数，额外验证个人预设。

### 核对画稿和动检帧段

请使用工作副本。第一条测试命令验证光栅落笔与清除，在已有 DGA 中添加跨越选区的矢量线，比较矩形和套索删除与完整图层运算的结果。它核对保留的线端、渲染像素和撤销。请选择带可编辑线条平面的 DGA，以及绑定 Delete 和 Command + 退格的配置。第二条测试命令加载所选全部轨道，跳到从 1 开始计数的指定帧，并从该帧退出。请为 PPM 截图准备新目录。

```sh
D=build/studio
cmake --build "$D" --target retas_studio_workbench
"$D/retas_studio_workbench" "$D/retas_render_worker" --drawing "$DGA" "$PROFILE"
"$D/retas_studio_workbench" "$D/retas_render_worker" --motion "$CUT" 24 "$CAPTURE_DIR"
```

画稿检查分别报告整层运算耗时和从快捷键到编辑提交的时间。后者包括分派按键、等待编辑线程和更新视图，不含屏幕扫描显示时间。矩形删除紧接在落笔之后，套索删除紧接在撤销之后。比较两个版本时，请用同一张画稿，按相同顺序分别比较两种操作。

有 GPU 计算管线时，用 `"$D/retas_studio_compute" "$D/retas_render_worker" "$CUT" 1 24` 比较前 24 帧。核对实际计算次数，区分 GPU 执行和 CPU 回退。程序分别比较透明和不透明背景下的输出。帧段应在工程时长内。

### 对照手写律表和电子律表

请选择至少有两张可读参照、且工程根目录里有图片的卡。检查程序会打开主副视图，翻页、缩放、回到电子律表，再从缩略图打开完整图片。程序核对浏览参照前后的选中画张、曝光和播放头位置。请为 PPM 截图指定独立的输出目录。

```sh
D=build/studio
cmake --build "$D" --target retas_studio_workbench
"$D/retas_studio_workbench" "$D/retas_render_worker" --sheet-pages "$CUT" "$CAPTURE_DIR"
```

### 检查圈涂和子工具修改

```sh
D=build/studio
cmake --build "$D" --target retas_studio_processing retas_studio_workbench retas_studio_pixels
"$D/retas_studio_pixels"
"$D/retas_studio_processing"
"$D/retas_studio_processing" --enclose 5
"$D/retas_studio_workbench" "$D/retas_render_worker"
```

像素测试按独立队列搜索可达区域，与行程算法比较。工具测试覆盖错位断口、狭缝、孤立墨点和真实闭合的小孔，在向量宽度和分带边界附近逐像素比较标量和并行结果。计时命令分别报告三种分辨率首次和后续生成蒙版的时间。输入图像已在内存中，计时不含手势处理、写入颜色和显示。

工作台测试从两种编辑器分别注册副本，切换到第二种输出，重开配置并恢复登记时的手势。还会在普通矢量线上编辑控点和不透明度，检查分割和撤销。测试使用模拟输入。数位板投递和屏幕显示延迟需要在实机测量。

工作台还会在独立配置中修改导入工具的输入和输出，重新读取配置并检查注册时的默认值。这一步验证设置，实际绘制结果另行检查。工具测试在 4,097 个位置把存档曲线与三次多项式对照，并检查裁切、撤销、重做和重开 DGA。iPad 模拟器用例 `testPlaceCurveWithoutKeyboard` 在精简模式下改现有工具的输入，退一点，确认三次曲线，再检查撤销和重做。手指绘画只在用例的临时配置中开启。

同一工作台还检查移动栅格、单独移动网点和圆形文字编辑后的撤销与存档。要检查真实橡皮预设，可在工作台渲染进程路径后加 `--eraser-tools "$CAPTURE_DIR" "$ERASER_SUT"`。可一次传入多个 SUT 路径，每个文件应含一支橡皮。测试会重开独立预设，擦除一笔并撤销，再以模拟笔尾重复操作。

### 比较盖印、矢量路径和画面更新

```sh
D=build/studio
cmake --build "$D" --target retas_studio_warp_curve star_brush_profile star_warp_profile star_vector_warp_profile
"$D/retas_studio_warp_curve" run
"$D/star_brush_profile" "$BRUSH_LIBRARY"
"$D/star_brush_profile" --pressure
"$D/star_brush_profile" --circles
"$D/star_brush_profile" --large 5
"$D/star_warp_profile" --verify-stroke
"$D/star_warp_profile" 2520 1680 384 125 2 1 125 4
"$D/star_vector_warp_profile" 3840 2160 256 540 6 1 1 125
```

液化计时前，在可用的 GPU 上执行 `--verify-stroke`。各模式轮流在 2520 × 1680 画张中央和边缘绘制，部分笔迹跨出画张。程序在第一次移动和之后每五次移动时比较并行 CPU 与 GPU 的预览像素，直到第 125 次移动。还会核对串行 CPU 仅在最后渲染一次的结果、预览期间的原稿以及提交、撤销、重做后的画面。某种模式始终没用到 GPU 时检查会失败。此检查不计显示器延迟。

曲线测试比较直线和曲线，覆盖四种分辨率、五种笔刷直径和七种模式。程序在每条路径的 16,385 个位置复查编码结果。将 `peak_px` 与 `grid_unit / 16` 比较，通过 `parts` 查看拟合所用的二次曲段数。误差上限针对这些采样点。

[笔刷检查程序](../../tests/studio/brush_profile.cpp)接受单个 MessagePack 笔刷库或包含多个库的目录。它比较边画边显示、连续画完和关闭缓存三种路径的结果。短笔没有留下痕迹时，程序会用较长路径复试并单独打印随机种子。比较混色和水彩边缘时，每次只改变一个设置。两条 STAR 路径结果相同只能说明内部一致，跨软件比较还需要对方输出的参照像素。

用 `--pressure` 比较四种笔径计算方法。路径 0 逐次计算设备校准和笔刷响应，路径 1 查合并表。路径 2 和 3 接收已校准的值，分别使用预计算和直接计算。程序检查结果一致后，以纳秒报告单次采样用时。网格 0 使用任意浮点采样。用 `--circles` 重复测试 16、64、384 像素的圆笔尖，用 `--large 5` 把每种 512 像素笔尖和混色组合各测五次。后两项以毫秒报告每笔用时，并比较重复绘制的像素。

两种笔迹测试的前四个参数都是宽、高、笔刷直径和移动次数。[光栅程序](../../tests/studio/warp_profile.cpp)随后接收运算后端（0 为 CPU、1 为 GPU、2 为自适应）、是否并行（0 或 1）、输入频率和重复次数。频率为零时直接测量变形和采样阶段。按频率输入时，分别记录设备名、CPU 和 GPU 批次数、首帧、最新输入到生成 RGBA 的时间以及抬笔时间。保留首轮和热身后的结果。[矢量程序](../../tests/studio/liquify_profile.cpp)在移动次数后接收线条数、是否用材质笔刷、是否附加光栅层和输入频率。它测量 CPU 变形以及像素更新到达调用方的时间。两种测试均不含屏幕扫描显示时间。

## 设备和显示器检查

事件回放能检验引擎收到的采样数据。测量数位板还需要硬件、驱动和输入回调时间序列。分别记录事件频率、排队时间、渲染时间和屏幕显示延迟。

在画布上用数位笔画几笔，打开 **设置 > 画笔 > 采样详情**。四个标签从左到右显示笔刷线程最近处理的四次落笔，最新一笔在左侧。记录仅留在内存。保持画笔、画布倍率和数位板相同，分别在窗口和全屏下画同样的转折，逐项比较最长采样间隔、事件送达时间、排队时间、单批运算时间和帧间隔。各项峰值可能来自不同的事件。

标签显示事件率（`event_hz`）。时间戳率（`hz`）只统计输入时钟向前推进的次数。两者都用间隔数除以首尾时间戳之差。例如，1 秒内收到 201 个事件，只有 65 个不同的递增时刻，事件率为每秒 200 次，时间戳率为 64 Hz。多个笔轴事件可以共用一个时间戳。CSV 分别记录重复、倒退和缺失的时间戳数。出现倒退或缺失时，事件率留空。两个频率均不计补点和停笔时的定时盖印，入队数包含定时盖印。

[SDK 构建脚本](../../tools/ci/dependencies.py)会应用 [SDL 笔输入补丁](../../tools/ci/sdl-pen.patch)。Windows 版按时间顺序读取合并的笔迹点，有高精度计数器时使用它计时。Android 版先读每批移动事件中的历史点，再读当前位置。macOS 版在收到笔包时分配序号，序号缺口能反映接收之后的不连续。测量硬件扫描率还需要设备端记录。

分别打开和关闭**稀疏拖动补点**，比较快速画出的 U 形弯。开启时，直线拖动间隔超过 10 毫秒就补一个中点。急转时，STAR 根据屏幕距离和防抖等级，在转折后的线段上最多补三个点。关闭防抖时，手绘曲线在急转处保留原始采样。横线表示没有测量数据。画面提交时间不含屏幕扫描。

在主屏两侧分别测试浮窗。把面板拖过缩放比例不同的屏幕，收起后拖动标题，再在目标屏幕展开。开关系统透明度设置，检查停靠轮廓和文字可读性。离屏渲染能检查纹理透明度和几何，独立浮窗背后其他窗口的实际观感由桌面合成器决定。
