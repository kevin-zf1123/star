# STAR 桌面 SDK

[English](README.md) · [镜头编辑接口](editing.zh.md) · [方法和数据格式](operations.zh.md) · [扩展接口](providers.zh.md) · [设置与打包](settings.zh.md) · [远程画卡](remote.zh.md) · [C ABI](include/retas/star.h) · [C++ 包装](include/retas/star.hpp) · [Python 客户端](python/star_sdk.py)

可在 **插件管理器** 中安装 ZIP，或选择包含原生动态库和 UTF-8 清单的目录。macOS 默认使用运行中的应用包同级的 `plugins/`，个人偏好保存在用户的 STAR 配置中。用户启动监听器后，其他应用也可以在本机调用 STAR。两条路径都操作当前聚焦的镜头。无界面程序 `star_sdk_host` 可以打开一个镜头执行自动化操作。

[高级摄影表插件](advanced-time-sheet/README.zh.md)提供制作面板、带类型的设置和连接当前镜头的 Windows 编辑器。Windows 在没有指定目录或已有个人插件目录时，使用随程序分发的 `plugins` 目录。

## 构建示例

在 SDK 源码目录下运行。需要 CMake 3.25 或更高版本、Ninja 和面向编辑器平台与架构的 C11 编译器。ABI 2 示例还需要 C++17 和 nlohmann_json 3.11 或更高版本的 CMake 包。找不到该包时只编译 C 钢笔示例。公开的 C 和 C++ 头文件本身无需 JSON 库。

```sh
cmake -S . -B build/sdk -G Ninja -DCMAKE_INSTALL_PREFIX="$PWD/build/prefix"
cmake --build build/sdk --target install
cmake -S build/prefix/share/star-sdk/examples -B build/client -G Ninja -DCMAKE_PREFIX_PATH="$PWD/build/prefix"
cmake --build build/client
```

依赖安装在其他位置时，将相应前缀用分号分隔加入 `CMAKE_PREFIX_PATH`。使用 `find_package(RetasSDK 1.1 CONFIG REQUIRED)`，为模块私有链接 `RetasSDK::Plugin` 并定义 `RETAS_PLUGIN_IMPLEMENTATION`。独立安装提供头文件、CMake 目标、示例和 Python 客户端。两个宿主程序来自桌面 STAR 构建。执行以下命令前将其 `bin` 目录放到 PATH 中。

| 示例构建目录 | 模块 | 可验证的功能 |
| --- | --- | --- |
| `plugins` | [钢笔辅助线](examples/guides.c) | 使用 ABI 1 控件切张，在 DGA 上提交一条带压力的线。 |
| `providers` | [画稿实验室](examples/workbench.cpp) | 查询画稿、改变不透明度、将压力处理器串入笔触、预览负片效果或往返读写示例 RGBA 文件。 |
| `providers` | [摄影表检查器](examples/sheet.cpp) | 跳转曝光，检查延续格和空格，预览播放列表。 |
| `providers` | [流媒体](examples/media.cpp) | 读写 PCM16 WAV 和无损 RGBA 帧序列。 |
| `providers` | [审片](examples/pipeline.cpp) | 先启用画稿实验室，再浏览墨水色卡、定位空曝光并校验候选命令。 |
| `providers` | [远程画卡任务](examples/remote.cpp) | 将资产绑定到个人分支，将检查点文件放入队列，供独立传输服务取用。 |

可先检查目录，不加载代码。在 **插件管理器** 里点 **插件目录** 选择手动安装的模块目录。选中一行，点 **启用**，再点 **应用更改 > 应用**，逐项确认权限。默认在独立进程中加载。代码、清单、权限、运行方式和目录选择均一致时，编辑器会复用本机授权。打开扩展面板选择插件提供的面板。注册命令可用于菜单、快捷键编辑器和自动动作。

```sh
star_sdk_host --plugins build/client/providers --check
STAR --demo --plugins build/client/providers
```

启动时显式启用示例可传入 `--enable-plugin studio.sample.workbench` 和 `--plugin-grants ui,commands,document.read,document.write,production.read,events,tools,filters,formats,services,jobs,storage`。单独的启用记录无法给 ABI 2 模块增加权限。`--trusted-plugin` 仅在本次启用时申请进程内加载。两种模式都以相同的系统账号执行原生代码。独立进程可以隔离崩溃，不提供文件或网络沙箱。请只安装可信来源的代码。

打开 **偏好设置 > 插件**，或在 **插件管理器** 中双击已启用且提供设置页的插件。[声明指南](settings.zh.md)说明了分页、带类型的选项、条件控件、安装、依赖和授权。可参考[画稿实验室](examples/workbench.json.in)、[流式媒体](examples/media.json.in)和[远程画卡](examples/remote.json.in)的完整声明。批处理调用可加 `star_sdk_host --settings /absolute/path/to/settings.json` 测试保存的配置。

### 创建 C 模块

[项目工具](python/star_plugin.py)生成一个含公开命令的 ABI 2 模块。安装后在 SDK 目录运行以下命令。源码目录和 ZIP 都要使用新名称。打包时调用 `star_sdk_host` 检查目录，只包含选择的动态库和清单。其他依赖和许可证请单独附上。

```sh
python3 python/star_plugin.py new build/my-plugin studio.example.inspect
cmake -S build/my-plugin -B build/my-plugin-build -G Ninja -DCMAKE_PREFIX_PATH="$PWD/build/prefix"
cmake --build build/my-plugin-build
python3 python/star_plugin.py pack build/my-plugin-build/plugins/studio.example.inspect.retas-plugin.json build/inspect.zip
```

## 从其他应用调用 STAR

示例使用内存中的镜头，包含 15 张画稿和重复曝光。Python 客户端在另一个进程运行，继承相同的环境变量。这段脚本启动本地子进程，查询后退出，不写工程文件。

```sh
export STAR_SDK_TOKEN="$(python3 -c 'import secrets; print(secrets.token_hex(32))')"
star_sdk_host --demo --sdk-port 41972 --sdk-grants production.read,commands,events &
host=$!
python3 - <<'PY'
import sys, time
sys.path.insert(0, "build/prefix/share/star-sdk/python")
from star_sdk import Client
client = Client(41972, "sheet")
for attempt in range(100):
    try:
        print(client.context())
        break
    except ConnectionRefusedError:
        if attempt == 99:
            raise
        time.sleep(0.05)
PY
kill "$host"
wait "$host"
unset STAR_SDK_TOKEN
```

连接桌面编辑器时，用相同的 `--sdk-port` 和 `--sdk-grants` 启动 `STAR`，打开需要的工程。监听器只绑定 127.0.0.1。持有令牌的人共享已配置的权限。客户端名用于区分回执和回传来源。每次通过环境变量提供新的 32 到 4096 字节密钥。STAR 在启动子进程前将它从环境中移除。不传端口时监听器关闭。

单次检查可以通过管道每行传一条请求。这个宿主会填入省略的会话字段。二进制响应在标准输出中只报告字节数。要取得字节内容，可使用原生 ABI 或通过本地监听器调用 `Client.packet`。

```sh
printf '%s\n' '{"method":"timeline.get","params":{"bank":"derived","track":0,"first":0,"count":6}}' |
  star_sdk_host --demo --sdk-grants timeline.read
```

打开现有镜头时将 `--demo` 换为 `--project path`。制作任务写入已关联的 ATS。绘画编辑保留在内存，需要显式导出。命令行支持多次指定 `--enable-plugin`，共用一份 `--plugin-grants` 允许列表。每个模块只获得自己声明的权限。

## ABI 2 所有权

可选的 [C++17 适配器](include/retas/star_provider.hpp) 为带有调用方法的类处理消息复制、关闭和异常。各类型的数据见[扩展接口](providers.zh.md)。

C 模块包含 `<retas/star.h>`，C++ 模块包含 `<retas/star.hpp>`。使用 C 链接导出入口。模块核对 ABI 和两张表的大小，填写结果表大小、ABI、状态指针、调用回调和可选的关闭回调。成功时返回 `RETAS_OK`。稳定的扩展项 ID 见[示例清单](examples/workbench.json.in)。

```cpp
#include <retas/star.hpp>

extern "C" RETAS_EXPORT int32_t RETAS_CALL
star_plugin_load_v2(const star_host_v2* host, star_plugin_v2* result);
```

模块拥有自身状态，初始化失败时自行释放。宿主表借用到关闭回调结束。消息指针只在本次调用期间有效。成功时在返回前同步响应一次，失败时最多响应一次。异常必须在 C 边界内捕获。包装层把响应复制到 `star::Result`。仅在所属线程的调用回调期间访问宿主。关闭回调返回前结束模块自己的工作，解除所有回调。

交互调用会占用编辑器响应时间。独立宿主对工具、自定义控件、叠加层和光标的同步调用设置 400 毫秒时限。加载和其他同步调用的时限为十秒。关闭时 STAR 短暂等待正常退出，随后终止卡住的子进程。进程内回调仍可能导致编辑器阻塞或崩溃。耗时计算使用 `job.start`。编辑中断时先核对目标再决定是否重试。

## ABI 1

[原版头文件](include/retas/plugin.h)与[清单](examples/pen-guide.json.in)使用 `retas_plugin_load`。目录扫描覆盖本层的 `*.retas-plugin.json` 文件和管理器安装的 `*.star-plugin` 目录。ID 唯一。库必须是与清单同目录的普通文件。加载器拒绝带目录的库名和符号链接。扫描失败保留当前模块，扫描成功卸载当前模块。缺少独立宿主不会自动退回进程内。

- `ui` 在加载阶段注册按钮、滑杆和下拉列表。ID 非零且唯一。宿主复制标签、提示和菜单文字。滑杆端点必须有限且严格递增。下拉项从零计数。
- `commands` 可在激活回调中请求上一张、下一张、撤销、重做、钢笔、橡皮擦或油漆桶。
- `draw` 先设置上下文大小，取得当前画稿，再将原样的上下文和笔触一起传回。坐标单位为画稿像素，压力范围 [0,1]，宽度 1 到 100 像素。颜色从低位到高位依次为红绿蓝和 Alpha，各占 16 位。上下文过期时应重新开始手势。空曝和只读参考图没有可写目标。

SDK 不传递编辑器拥有的 C++ 对象、控件指针或 GPU 资源。移动端不提供桌面原生模块或外部监听器。
