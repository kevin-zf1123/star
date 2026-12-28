# STAR 高级摄影表

**richard** 的插件把当前镜头与 ATS 文件关联起来，可以查看制作进度，在 STAR 原生时间轴上定位未完成画张。Windows 包还提供独立的高级摄影表编辑器。

## 关联已有镜头

1. 在「环境设置 > 插件」中按作者或 `ATS` 标签找到「高级摄影表 · Advanced Time Sheet」。插件默认停用。启用后核对权限并应用变更。
2. 在 STAR 打开镜头。如果尚未关联律表，在插件的「律表联动」设置中打开「指定 ATS 文件」，选择匹配的 `.ats.json` 并应用设置。
3. 在插件面板点击「关联与刷新」。STAR 检查图层顺序、时长和帧率。已经关联工程的镜头会校验工程 ID。如需改用另一个工程，请通过 STAR 原生制作管理界面切换。
4. 「查看制作进度」显示完成数。当前画张匹配成功时还会显示负责人和完成状态。「下一张未完成」按作画分类和循环设置定位，跳过当前任务、匹配有歧义的画张和重复曝光。

macOS 分发包将插件放在 `STAR.app` 同级目录。Windows 请完整解压，STAR 优先读取已指定的插件目录或已有的个人插件目录，再读取随程序分发的 `plugins`。如果正在使用其他目录，可在插件管理器中导入分发包 `plugins/<包 ID>.star-plugin/` 下的原始 ZIP。Linux 和 FreeBSD 用户请在插件管理器中安装 `advanced-time-sheet.zip`。个人偏好和授权保存在本机 STAR 配置中。

## 在 Windows 上联动作画

打开工程包外已保存、带工程 ID 的 ATS 及其关联的 SXF。在插件面板或制作面板点击「打开高级摄影表」。插件从 `STAR.exe` 同级的 `advanced-time-sheet/` 目录启动 `AdvancedTimeSheet.exe`，连接当前镜头。编辑器需要 .NET Framework 4.8。请保留同目录的辅助 DLL、主题和许可文件。也可单独运行编辑器，将作画软件设为 STAR。

编辑器核对会话、工程和文件后刷新关联，跟随匹配的画张，与 STAR 同步透光台登记。跳转画张时，两端应使用同一份 SXF 和能够唯一匹配的画稿。负责人和完成状态通过已保存的 ATS 同步。切换软件前请等待编辑器完成保存。如果保存时文件已被另一端修改，请重新加载律表，核对涉及的字段后再试。其他桌面平台可在外部修改文件后手动刷新。

停用插件会关闭连接，编辑器中的工作请单独保存。连接闲置 15 分钟后也会失效。请关闭断开连接的编辑器，再点击「打开高级摄影表」重新连接。移除插件会移除 STAR 内的联动功能，保留独立的 Windows 编辑器和个人 ATS 文件。

## 从源码构建

构建桌面目标 `star_advanced_time_sheet` 和 `star_sdk_host`。单配置构建在构建目录的 `sdk/advanced-time-sheet/plugin` 下生成清单和动态库。使用 SDK 的 `star_plugin.py pack` 打包为插件管理器可安装的 ZIP。原生模块使用 ABI 2 的声明接口，通过 `params.settings` 接收偏好。

打包 Windows 版时，在已配置 Git、Python、clang-cl、Windows SDK、.NET SDK 和 .NET Framework 4.8 目标包的 64 位开发者终端执行以下命令。输出目录应为待分发的 STAR 可执行文件旁的新目录。

```sh
python sdk/advanced-time-sheet/build_editor.py dist/advanced-time-sheet
```

脚本读取 [retas-patches](https://github.com/kevin-zf1123/retas-patches) 的固定源码，在临时目录应用会话适配，再编译编辑器、原生 SXF 读取器和 64 位工具栏。传入 `--repository` 可使用本地 Git 对象库。交叉构建使用 Mono 的 `mcs`，通过 `--mingw` 指定 LLVM-MinGW 的 bin 目录，`--framework` 可指定 4.8 参考程序集目录。编辑器附带贡献者许可及 Aqua、Lucide 声明。独立的可选主题包内含其许可和可编辑源文件。
