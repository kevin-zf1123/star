# RETAS Studio 扩展 SDK

[English](README.md) · [ABI 头文件](include/retas/plugin.h) · [C 示例](examples/guides.c) · [清单模板](examples/pen-guide.json.in)

桌面扩展由一个原生动态库和一份 UTF-8 清单组成，放在用户选择的目录中。宿主在扫描阶段读取清单，默认在启用时为模块启动独立进程并插入控件。用户显式选择信任后，本次启用才会在编辑器进程中加载该模块。ABI 使用 C 类型，开发扩展无需编辑器源码、窗口库或 Qt。

## 独立构建示例

在 SDK 目录下运行以下命令。需要 CMake 3.25 或更高版本、Ninja，以及面向编辑器目标平台和架构的 C11 编译器。

```sh
cmake -S . -B build/sdk -G Ninja -DCMAKE_INSTALL_PREFIX="$PWD/build/prefix"
cmake --build build/sdk --target install
cmake -S examples -B build/example -G Ninja -DCMAKE_PREFIX_PATH="$PWD/build/prefix"
cmake --build build/example
```

在编辑器中打开“扩展 > 选择目录”，选中 `build/example/plugins`，核对所需能力，在 **Pen guide** 旁点击“独立启用”。示例可切张，并在可编辑的 DGA 上提交水平线或垂直线。每条线都是一笔独立的钢笔操作。面板空间不足时，可通过“全部控件”访问完整列表。命令行入口为 `RetasStudio --plugins /path/to/plugins --enable-plugin studio.sample.guides`。

C++ 工程使用 `find_package(RetasSDK 1 CONFIG REQUIRED)`，为模块私有链接 `RetasSDK::Plugin`，编译入口时定义 `RETAS_PLUGIN_IMPLEMENTATION`。在定义函数前包含 `<retas/plugin.h>`，使用 C 链接方式导出以下入口。

```cpp
extern "C" RETAS_EXPORT int32_t RETAS_CALL
retas_plugin_load(const retas_host_v1* host, retas_plugin_v1* result);
```

## 发现与启用

宿主扫描指定目录本层以 `.retas-plugin.json` 结尾的文件。示例根据目标系统生成实际库名。以下为 DLL 的清单示例。

```json
{
  "abi": 1,
  "id": "studio.sample.guides",
  "title": "Pen guide",
  "library": "pen-guide.dll",
  "capabilities": ["ui", "commands", "draw"]
}
```

ID 非空，在目录中唯一，仅包含 ASCII 字母、数字、点、下划线或连字符。库必须是与清单同目录的普通文件。加载器拒绝带目录的名称、绝对路径和符号链接。重扫成功后，管理器关闭已载入的模块并替换列表。清单解析失败时，原列表和已启用的模块保持不变。

| 能力 | 入口 | 使用范围 |
| --- | --- | --- |
| `ui` | `add_control` | 加载阶段在工具面板或属性面板注册按钮、滑杆和下拉列表。 |
| `commands` | `command` | 响应控件时请求上一张、下一张、撤销、重做或切换到受支持的工具。 |
| `draw` | `get_context`、`pen` | 响应控件时查询当前目标，提交一笔包含压力的 DGA 钢笔笔触。 |

启用时，用户授予清单请求的能力。默认每个扩展启动一个 `retas_extension_host`。编辑器传入已核对的库路径和能力，子进程在加载代码前复查清单。宿主复制控件描述，通过本机通道传输命令、上下文值和笔触采样。编辑线程再次检查能力、画稿代次和目标平面。调用时检测到通道中断，编辑器会卸载该扩展的控件，不会自动重试已经发出的编辑。

**进程内…** 要求用户显式信任本次启用。对应的启动参数为 `--trusted-plugin id`。独立宿主缺失时不会自动退回进程内。进程内扩展崩溃可能导致编辑器退出。进程分离可隔开扩展意外退出造成的影响，但两个进程仍使用同一系统账号，未提供文件或网络沙箱。请仅安装可信来源的代码。

## 所有权与失败处理

1. 访问表之前检查 `host->abi`、`host->size` 和 `result->size`。向 `result` 填写表大小、ABI、不透明状态指针、激活回调和可选的关闭回调。初始化失败时由扩展清理已分配的状态。
2. 控件 ID 在模块内唯一且非零。注册时宿主复制标签、提示和菜单文字。滑杆上下界须有限且严格递增，初值在范围内。下拉列表传回从零开始的整数下标。回调参数仅在本次调用期间借用。宿主函数表可保留到关闭回调结束。
3. ABI 回调在所选进程的所属线程同步执行。编辑器在窗口线程执行对应的应用动作，并等待本次调用结束。扩展自行捕获 C++ 异常，按接口返回 `retas_status`。阻塞的处理器会阻塞输入和呈现。管理器拒绝嵌套管理操作。
4. 提交钢笔前设置 `retas_context_v1::size`，获取当前上下文并原样传回。宿主核对画张 ID、代次、图层和平面身份。切张、撤销和其他编辑可能使旧上下文失效。收到 `RETAS_STALE` 时丢弃旧手势，下次操作重新查询。空曝与只读参考图没有可写目标。
5. 坐标单位为画稿像素。压力是 `[0, 1]` 内的有限值。笔宽遵照 Stylos 像素设置，范围为 1 至 100，四舍五入为整数。颜色为 64 位无符号数，从低位到高位依次是红、绿、蓝和 Alpha，每通道 16 位。`0xffff00000000ffff` 表示不透明红色。
6. 关闭回调返回前，扩展需要结束自身工作，解除所有可能进入模块代码的外部回调。宿主释放控件并卸载库。编辑接口仅在激活回调期间可用。

SDK 不跨 ABI 移交应用文档、窗口对象、GPU 句柄或需要 C++ 分配器管理的对象。具体校验和失败处理见[宿主实现](../src/studio/plugins/manager.cpp)与[行为测试](../tests/studio/plugins.cpp)。
