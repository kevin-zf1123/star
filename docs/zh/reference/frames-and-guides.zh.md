# 移动画稿中的画框、调整纸张与编辑消失点

[English](../../reference/frames-and-guides.md) · [文档索引](../README.zh.md)

需要让镜头在播放时运动，请使用[时间轴摄像机](../studio.zh.md#编组轨道与设置摄影)。这里的操作编辑 CEL 或 DGA 页面中保存的辅助框和消失点。移动辅助框只调整参数，按画框调整纸张时还可能裁切画稿。

## 移动画框

找到画框图层 (`0x40001000`)，用从零开始编号的 [`FrameTarget`](../../../include/retas/frame_move.hpp) 指定原点平面或摄影框平面。同一图层可以包含两者。

| 平面 | 位置来源 | 可用操作 |
| --- | --- | --- |
| 原点 `0x40001008` | 按文档 DPI 换算页面长度字段 2 和 3。平面内的点是局部坐标缓存。 | 平移。数值控件显示缩放 100、角度 0。 |
| 摄影框 `0x40002008` | 平面局部坐标加图层偏移 | 平移、等比缩放 10% 至 1000%、旋转 −180° 至 180° |

平面数据开头是两个大端序的 32 位有符号坐标和两个双精度浮点数，后两者代表缩放和角度。编解码器保留尾部字节。`frame_parameters` 默认返回世界坐标。用 `frame_geometry` 取得四个角点，用 `frame_print_geometry` 取得[打印](printing.zh.md)需要的外框、安全范围和定位标记。

下例把画框向右移动 24 像素、向上移动 8 像素。传入已结束其他编辑的文档和一个已有画框。示例中视图与文档的坐标一致。

```cpp
#include <retas/document.hpp>

void offset_frame(retas::Document& doc, retas::FrameTarget target) {
    using namespace retas;
    const FramePoint from{40, 50}, to{64, 42};
    doc.begin_frame_move(target);
    try {
        doc.begin_frame_drag({FrameDragOperation::Translate, from, from, {}});
        doc.update_frame_drag(to, to);
        doc.release_frame_drag();
        doc.accept_frame_move();
    } catch (...) {
        if (doc.has_frame_move())
            doc.cancel_frame_move();
        throw;
    }
}
```

[拖动处理函数](../../../src/tools/frame_move.cpp)从起始的世界坐标计算平移，每次更新都使用总位移。位移为零时跳过写入。要恢复拖动前的状态，请用取消。视图有变换时，分别传入实际的视图坐标和世界坐标。

摄影框的四角各有 8 × 8 的缩放把手。拖动内部可平移，拖动外部可旋转。缩放时，用光标到轴心的当前距离除以起始距离，两个距离都在视图中计算。起始距离必须大于零。按住 Shift 时，旋转差值向零截到 45° 的整数倍。预设 0 至 4 分别把缩放后、旋转前的矩形对齐到左上、左下、中心、右上和右下。

松开只结束这一次拖动。确认会结束编辑并增加一条撤销记录，即使参数没有改变。取消会恢复面板中的数值，退出时不增加记录。目标仍标有待保存状态。撤销原点移动时，会使用回放当时的图层偏移。

## 适应摄影框或修改纸张设置

`fit_camera_frame_target` 按存储顺序取第一个画框图层。它把各原点平面和摄影框平面变换后的非空边界合在一起，隐藏的辅助框也参与计算。然后加上图层位置，按 `BaseInfo::lengths[6..9]` 扩出四侧余白。第一个图层没有可用角点时，只在其位置周围加余白。若宽高与原页面相同，即使原点不同，也保持页面原样。

[`change_paper_setting`](../../../include/retas/paper_setting.hpp) 按顺序处理三个步骤。

1. 把当前画框宽、高分别乘以指定倍率 (1 至 10)，取整后加上该方向的两侧余白。按[基准点 1 至 9](canvas-geometry.zh.md#基准点和裁切坐标)放置。
2. 应用指定的百分比 (10 至 100)。宽高乘以 `原百分比 / 新百分比`，DPI 按 `(原 DPI / 新百分比) × 原百分比` 计算。例如从 100 改到 50，像素宽高和 DPI 都翻倍，物理尺寸保持不变。
3. 将画框与纸张的内侧区域对齐。位置 1 至 5 分别为左上、右上、右下、左下和中心。画框模式 0 固定居中。其他模式使用第一个画框图层的原点。没有该平面时，需分别检查 `frame_position_applied` 和 `accepted`。

[处理函数](../../../src/document/document_geometry.cpp)会先在副本中完成全部准备。按摄影框调整时，先移动图层，再在图层局部坐标中裁切。确认修改纸张设置会清空选区和双向历史，即使只改了画框位置。启用备份且需要执行几何变更时，[备份写入器](../../../src/document/paper_setting.cpp)会编码调整前的画稿，包括未保存的笔迹。对已有的普通文件，写入器依次检查所在目录和上面两级目录，优先使用最近工程的 `Backup` 子目录。找不到工程时，使用源文件旁的 `Backup` 子目录。未命名或源文件缺失时，通过 `PaperSettingBackup::unnamed_destination` 指定位置。备份文件写出后，后续操作失败也会保留它。成功时从 `backup_path` 读取路径。

## 放置消失点

[消失点](../../../include/retas/vanishing_point_move.hpp)属于图层 `0x40020000` 和平面 `0x40000080`。每个点记录横向长度、纵向长度和选中标志。头部保存点数、角度步长、颜色和可选的不透明度。[读取函数](../../../src/tools/vanishing_point_move.cpp)按每条记录 44 字节核对实际可用长度。进入编辑时，12 字节头部默认使用 50% 不透明度。不支持的角度步长会取 5°。编解码器保留头部、点列表与外层的尾部数据。

- 按下时按列表顺序检查投影中心，每个点的命中区是以它为中心的 8 × 8 矩形。第一个命中的点生效。按住 Alt 点击可删除该点。
- 当前点数少于十个时，点击空白处会增加一个点。已保存的第十个以后的点仍然可以编辑。拖动时第一次更新才选中正在移动的点。
- 视图有缩放时，按点的顺序把投影中心传给 `begin_vanishing_point_drag_projected`。先松开拖动，再应用数值设置。确认会把全部消失点参数作为一次操作记录。取消会恢复本次编辑开始时生效的参数。

## 命令行

以下示例要求输入文件包含对应的图层和平面。请使用实际的图层、平面序号。指定不同的输出文件名即可保留原图。

```sh
p=build/core/paintman_process
"$p" frame.cel moved.cel frame-move --layer 1 --plane 0 --frame-drag translate 40 50 64 42
"$p" frame.cel fitted.cel fit-camera-frame
"$p" frame.cel paper.cel paper-setting --paper-ratio 2 2 --paper-anchor 9 --paper-scale 100 --paper-frame-position 5
"$p" guides.cel points.cel vanishing-point-move --layer 1 --plane 0 --vp-click 120 80 0
```

[画框命令测试](../../../tests/frame_move_process_cli_contracts.cpp)和[消失点命令测试](../../../tests/vanishing_point_move_process_cli_contracts.cpp)提供独立输入样本。[适应摄影框](../../../tests/fit_camera_frame_contracts.cpp)和[纸张设置](../../../tests/paper_setting_contracts.cpp)分别验证几何与写回。
