# 从一次输入追踪到画稿变化

[English](../../reference/workbench.md) · [文档索引](../README.zh.md)

从能复现的动作入手。同一命令在面板里有效、快捷键无效时，先看按键绑定和焦点。命令改到了别的画张时，先查视图和工程，再追踪工具。[工作区设计](../workspace-design.zh.md)说明了这些状态分别归谁管理。

## 追踪一条命令

[查找替换颜色](color.zh.md)有多个入口，共用一个对话框。按命令标识 `STUDIO_REPLACE` 可以找到以下调用路径。

| 入口 | 检查位置 |
| --- | --- |
| 菜单 | [`App::update_menus`](../../../src/studio/app/menu.cpp) 设置名称和可用状态。`menu_action` 分发前检查手势、输入捕获、对话框和待完成的打开任务。 |
| 键盘 | [`App::keyboard` 和 `dispatch_shortcut`](../../../src/studio/app/shortcuts.cpp) 根据当前操作环境解析绑定。macOS 上，`claims_shortcut` 还会告知系统哪些按键由编辑器处理。输入框有焦点时，文字输入留在框内。 |
| 面板 | [色指定表按钮](../../../src/studio/app/color_chart.cpp)直接调用 `open_replace`，无需查询按键绑定。 |
| 结果 | [`open_replace`](../../../src/studio/app/replace.cpp) 初始化规则。`replace_preview` 获取所选画张的快照。`publish_replacement` 提交结果并让受影响的预览失效。 |

[`App::run`](../../../src/studio/app/main.cpp) 向 spiderUI 注册窗口回调。笔迹正在提交时，键盘和菜单事件可以暂缓执行。命令晚一帧出现时，跟进 [`App::idle`](../../../src/studio/app/app.cpp)。多指动作查[触摸路由](../../../src/studio/app/touch.cpp)，数位笔拖动查[画布输入](../../../src/studio/app/canvas.cpp)。

## 区分同一面板的多个实例

[`StudioLayout`](../../../src/studio/app/workspace.hpp) 为每个面板实例分配视图 ID。两个副视图可以属于同一种面板，分别保留自己的滚动位置和图片。零号视图是常驻的中央画布标签。查找实例状态时用视图 ID。

[`App::layout`](../../../src/studio/app/layout.cpp) 保存滚动位置，清空场景，再重新建立控件。`App::put` 把面板内的局部控件 ID 映射到场景 ID，同时处理父控件映射和独立窗口的坐标换算。下次布局时，场景 ID 可能被复用。要在多个实例间同步共享值，用 `sync_value` 或 `sync_text` 按局部 ID 查找当前控件。只需更新外观时，用 `redraw` 请求重绘。

- [停靠布局](../../../src/studio/app/docking.cpp)安排标签、把手和面板内容。[精简布局](../../../src/studio/app/liquid.cpp)也用 `panel_contents` 绘制普通面板的主体。修改共享控件时要在两种容器里检查。
- [文档焦点](../../../src/studio/app/documents.cpp)区分当前作画视图和面板跟随的视图。开启独立作画后，笔迹可以落在浮动画布上，时间轴仍控制主画布。
- [`position_paper`](../../../src/studio/app/canvas.cpp) 为显示画稿、实时笔迹和指针坐标提供映射。翻到已变换的透光台参考张时，选同一个参照点，核对画面位置和实际落笔位置。

## 检查贴边面板

把已经展开的液滴贴到窗口边缘。液滴仍可见时，面板应保持展开。让液滴收进边框，再把指针移回来，从液滴滑入面板。按住滑杆移到面板外，再松开。拖动过程中，滑杆应始终接收这次输入。

`DropPose::advance` 跟踪液滴收进边框的比例。目标和实际收起量都达到 98% 时才隐藏面板。实际收起量回到 10% 以下（含 10%），或液滴离开边缘时恢复。两个阈值之间留出间隔，避免来回移动时闪烁。`edge_fold` 给指针 260 毫秒越过间隙，子控件捕获输入期间也会保持面板打开。附着的翻页器跟随所属液滴。隐藏后的面板不拦截点击，也不再挤开其他面板。

## 运行相关检查

使用启用测试的[工作台构建](../../../README.md#build-and-run-studio)。每条命令都会把截图写入指定的目录。

```sh
D=build/studio
cmake --build "$D" --target retas_studio_workbench
out=$(mktemp -d)
for case_name in controls orbs paths files stage-ui desk
do
    mkdir "$out/$case_name"
    "$D/retas_studio_workbench" "$D/retas_render_worker" "--$case_name" "$out/$case_name" || exit 1
done
```

根据要验证的操作选择[工作台用例](../../../tests/studio/workbench.cpp)。

| 用例 | 检查内容 |
| --- | --- |
| `--controls` | 尺寸锁、输入焦点、翻页器、透光台翻页绘制和时间轴抓手 |
| `--orbs` | 精简模式快捷键、滑动手势、贴边位置和浮球连续放大 |
| `--detail` | 勾选组和矢量平面跨张复制，撤销、重开和丢弃过期的选线高亮 |
| `--paths` | 平面与图层菜单、笔刷路径和参考对位 |
| `--files` | 根目录图片、文件操作、CLIP 和压缩包编辑 |
| `--stage-ui` | 摄像机与轨道投影、落笔坐标、工作区顺序和翻页器焦点 |
| `--desk` | 停靠面板、透光台位置、重复拖入胶片、图库导航和精简模式完成标记 |

设备和绘制检查见[验证指南](../verification.zh.md)。
