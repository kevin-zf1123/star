# Contract index / 文档索引

[Build and run](../README.md) · [Architecture](architecture.md) · [中文架构](zh/architecture.zh.md) · [Headless commands](command-line.md) · [Verification](verification.md)

Use the English contracts for implementation. Where available, 中文 links open reader translations. [Resource accounting](resource-accounting-contract.md) governs capacity claims across features. For product comparisons use the named original version and separate static analysis, captured behavior and rebuild tests.

实现以英文契约为准。资源限制以[资源核算](zh/resource-accounting-contract.zh.md)为准。核对原版行为时请区分版本、静态分析、实际运行和复刻测试，具体入口见[验证索引](zh/verification.zh.md)。

## RETAS Studio

- [Desktop guide and cut checks](studio.md) · [工作台与工程检查](zh/studio.zh.md)
- [Workspace design and decisions](workspace-design.md) · [工作区设计和决策](zh/workspace-design.zh.md)
- [Spider drawings and non-destructive filters](spider-effects.md) · [Spider 单张与非破坏性滤镜](zh/spider-effects.zh.md)
- [Export artwork, animation and timing](exports.md) · [导出画稿、动画和时间轴](zh/exports.zh.md)
- [Project, renderer and history ownership](architecture.md) · [工程、渲染和撤销的所有权](zh/architecture.zh.md)
- [Brush paths, width and eraser semantics](brush-geometry.md) · [笔刷路径、线宽与橡皮](zh/brush-geometry.zh.md)
- [References and branch review](studio.md#light-table-and-review) · [透光台与送审](zh/studio.zh.md#透光台与送审)
- [Native extension SDK](../sdk/README.md) · [动态扩展 SDK](../sdk/README.zh.md)

Use the Studio guide and the [workbench commands](../src/studio/app/commands.cpp) for the available controls. The feature contracts also describe native PaintMan behavior and core operations that may only have a command-line entry point.

当前可用的界面操作以工作台指南和[工作台命令](../src/studio/app/commands.cpp)为准。功能契约也记录原版 PaintMan 的行为，部分内核操作只提供命令行入口。

## Drawing and input / 作画与输入

- [consecutive fill](consecutive-fill-contract.md)
- [frame move](frame-move-contract.md)
- [gap t05 tool](gap-t05-tool-contract.md) · [中文](zh/gap-t05-tool-contract.zh.md)
- [gradation](gradation-contract.md)
- [line curve](line-curve-contract.md)
- [line width](line-width-contract.md)
- [move plane](move-plane-contract.md) · [中文](zh/move-plane-contract.zh.md)
- [polyline](polyline-contract.md)
- [pressure setting](pressure-setting-contract.md) · [中文](zh/pressure-setting-contract.zh.md)
- [raster stroke](raster-stroke-contract.md)
- [stamp](stamp-contract.md)
- [stylos vector pen](stylos-vector-pen.md) · [中文](zh/stylos-vector-pen.zh.md)
- [tool option](tool-option-contract.md) · [中文](zh/tool-option-contract.zh.md)
- [transform command](transform-command-contract.md) · [中文](zh/transform-command-contract.zh.md)
- [vanishing point move](vanishing-point-move-contract.md)

## Canvas and workspace / 画布与工作区

- [adjust render](adjust-render-contract.md) · [中文](zh/adjust-render-contract.zh.md)
- [color workflow](color-workflow-contract.md) · [中文](zh/color-workflow-contract.zh.md)
- [document geometry](document-geometry-contract.md)
- [fit camera frame](fit-camera-frame-contract.md) · [中文](zh/fit-camera-frame-contract.zh.md)
- [light table render](light-table-render-contract.md) · [中文](zh/light-table-render-contract.zh.md)
- [light table text tools](light-table-text-tools-contract.md) · [中文](zh/light-table-text-tools-contract.zh.md)
- [page commands](page-command-contract.md) · [中文](zh/page-command-contract.zh.md)
- [paper setting](paper-setting-contract.md) · [中文](zh/paper-setting-contract.zh.md)
- [resolution raster](resolution-raster-contract.md)
- [sequence playback](sequence-playback-contract.md) · [中文](zh/sequence-playback-contract.zh.md)
- [text font backend](text-font-backend-contract.md) · [中文](zh/text-font-backend-contract.zh.md)
- [workspace ui](workspace-ui-contract.md) · [中文](zh/workspace-ui-contract.zh.md)

## Layers, selection and history / 图层、选区与历史

- [clear menu](clear-menu-contract.md) · [中文](zh/clear-menu-contract.zh.md)
- [floating paint capture](floating-paint-capture-contract.md) · [中文](zh/floating-paint-capture-contract.zh.md)
- [floating transform](floating-transform-contract.md)
- [layer plane workflow](layer-plane-workflow-contract.md) · [中文](zh/layer-plane-workflow-contract.zh.md)
- [layer selection bridge](layer-selection-bridge-contract.md) · [中文](zh/layer-selection-bridge-contract.zh.md)
- [paste content selection](paste-content-selection-contract.md) · [中文](zh/paste-content-selection-contract.zh.md)
- [raster color selection](raster-color-selection-contract.md) · [中文](zh/raster-color-selection-contract.zh.md)
- [selection carrier](selection-carrier-contract.md) · [中文](zh/selection-carrier-contract.zh.md)
- [selection clipboard workflow](selection-clipboard-workflow-contract.md) · [中文](zh/selection-clipboard-workflow-contract.zh.md)
- [selection color command](selection-color-command-contract.md) · [中文](zh/selection-color-command-contract.zh.md)
- [selection copy](selection-copy-contract.md) · [中文](zh/selection-copy-contract.zh.md)
- [selection copy paint](selection-copy-paint-contract.md) · [中文](zh/selection-copy-paint-contract.zh.md)
- [selection invert](selection-invert-contract.md) · [中文](zh/selection-invert-contract.zh.md)
- [selection layer bridge](selection-layer-bridge-contract.md) · [中文](zh/selection-layer-bridge-contract.zh.md)
- [selection morphology](selection-morphology-contract.md) · [中文](zh/selection-morphology-contract.zh.md)
- [selection tool](selection-tool-contract.md)

## Project and exposure sheet / 镜头与摄影表

- [cel folder](cel-folder-contract.md) · [中文](zh/cel-folder-contract.zh.md)
- [cut folder children](cut-folder-children-contract.md) · [中文](zh/cut-folder-children-contract.zh.md)
- [cut folder model path](cut-folder-model-path-contract.md) · [中文](zh/cut-folder-model-path-contract.zh.md)
- [cut folder root](cut-folder-root-contract.md) · [中文](zh/cut-folder-root-contract.zh.md)
- [cut folder root load](cut-folder-root-load-contract.md) · [中文](zh/cut-folder-root-load-contract.zh.md)
- [cut folder root manager](cut-folder-root-manager-contract.md) · [中文](zh/cut-folder-root-manager-contract.zh.md)
- [cut folder swf export](cut-folder-swf-export-contract.md) · [中文](zh/cut-folder-swf-export-contract.zh.md)
- [management file](management-file-contract.md) · [中文](zh/management-file-contract.zh.md)
- [mn6 archive](mn6-archive-contract.md) · [中文](zh/mn6-archive-contract.zh.md)
- [mng catalog](mng-catalog-contract.md) · [中文](zh/mng-catalog-contract.zh.md)
- [model thumbnail](model-thumbnail-contract.md) · [中文](zh/model-thumbnail-contract.zh.md)
- [score csv](score-csv-contract.md)
- [score page export](score-page-export-contract.md) · [中文](zh/score-page-export-contract.zh.md)
- [score sound](score-sound-contract.md)
- [score sound playback](score-sound-playback-contract.md) · [中文](zh/score-sound-playback-contract.zh.md)
- [score swf export](score-swf-export-contract.md) · [中文](zh/score-swf-export-contract.zh.md)
- [score workflow](score-workflow-contract.md) · [中文](zh/score-workflow-contract.zh.md)
- [tsf](tsf-contract.md)

## Persistence and interchange / 持久化与交换

- [application preferences](application-preferences-contract.md) · [中文](zh/application-preferences-contract.zh.md)
- [eps export](eps-export-contract.md) · [中文](zh/eps-export-contract.zh.md)
- [file workflow](file-workflow-contract.md) · [中文](zh/file-workflow-contract.zh.md)
- [native batch set preferences](native-batch-set-preferences-contract.md) · [中文](zh/native-batch-set-preferences-contract.zh.md)
- [native image output](native-image-output-contract.md)
- [native preference host](native-preference-host-contract.md) · [中文](zh/native-preference-host-contract.zh.md)
- [native storage](native-storage-contract.md)
- [raster export](raster-export-contract.md) · [中文](zh/raster-export-contract.zh.md)
- [resource accounting](resource-accounting-contract.md) · [中文](zh/resource-accounting-contract.zh.md)
- [swf export](swf-export-contract.md) · [中文](zh/swf-export-contract.zh.md)

## Vector / 矢量

- [vector airbrush effect](vector-airbrush-effect-contract.md) · [中文](zh/vector-airbrush-effect-contract.zh.md)
- [vector brush](vector-brush-contract.md)
- [vector canonical save](vector-canonical-save-contract.md) · [中文](zh/vector-canonical-save-contract.zh.md)
- [vector color bitmap selection](vector-color-bitmap-selection-contract.md) · [中文](zh/vector-color-bitmap-selection-contract.zh.md)
- [vector color primitive selection](vector-color-primitive-selection-contract.md) · [中文](zh/vector-color-primitive-selection-contract.zh.md)
- [vector coordinate topology](vector-coordinate-topology-contract.md) · [中文](zh/vector-coordinate-topology-contract.zh.md)
- [vector eraser](vector-eraser-contract.md)
- [vector indication](vector-indication-contract.md) · [中文](zh/vector-indication-contract.zh.md)
- [vector line color](vector-line-color-contract.md)
- [vector line edit](vector-line-edit-contract.md)
- [vector owner rendering](vector-owner-rendering-contract.md)
- [vector paint](vector-paint-contract.md) · [中文](zh/vector-paint-contract.zh.md)
- [vector paint history](vector-paint-history-contract.md) · [中文](zh/vector-paint-history-contract.zh.md)
- [vector paint menu](vector-paint-menu-contract.md) · [中文](zh/vector-paint-menu-contract.zh.md)
- [vector tool output](vector-tool-output-contract.md)
- [vector topology](vector-topology-contract.md)

## Filters / 滤镜

- [filter auto contrast](filter-auto-contrast-contract.md) · [中文](zh/filter-auto-contrast-contract.zh.md)
- [filter auto contrast document](filter-auto-contrast-document-contract.md) · [中文](zh/filter-auto-contrast-document-contract.zh.md)
- [filter color balance](filter-color-balance-contract.md) · [中文](zh/filter-color-balance-contract.zh.md)
- [filter color document](filter-color-document-contract.md) · [中文](zh/filter-color-document-contract.zh.md)
- [filter contrast document](filter-contrast-document-contract.md) · [中文](zh/filter-contrast-document-contract.zh.md)
- [filter convolution document](filter-convolution-document-contract.md) · [中文](zh/filter-convolution-document-contract.zh.md)
- [filter convolution low](filter-convolution-low-contract.md) · [中文](zh/filter-convolution-low-contract.zh.md)
- [filter dust](filter-dust-contract.md) · [中文](zh/filter-dust-contract.zh.md)
- [filter dust tool](filter-dust-tool-contract.md) · [中文](zh/filter-dust-tool-contract.zh.md)
- [filter gaussian document](filter-gaussian-document-contract.md) · [中文](zh/filter-gaussian-document-contract.zh.md)
- [filter gaussian low](filter-gaussian-low-contract.md) · [中文](zh/filter-gaussian-low-contract.zh.md)
- [filter hsv](filter-hsv-contract.md) · [中文](zh/filter-hsv-contract.zh.md)
- [filter level document](filter-level-document-contract.md) · [中文](zh/filter-level-document-contract.zh.md)
- [filter rgb24](filter-rgb24-contract.md) · [中文](zh/filter-rgb24-contract.zh.md)
- [filter selection](filter-selection-contract.md) · [中文](zh/filter-selection-contract.zh.md)
- [filter tone curve document](filter-tone-curve-document-contract.md) · [中文](zh/filter-tone-curve-document-contract.zh.md)
- [filter unsharp](filter-unsharp-contract.md) · [中文](zh/filter-unsharp-contract.zh.md)

## Batch / 批处理

- [batch operation](batch-operation-contract.md) · [中文](zh/batch-operation-contract.zh.md)
- [batch set catalog](batch-set-catalog-contract.md) · [中文](zh/batch-set-catalog-contract.zh.md)
- [batch set](batch-set-contract.md)

## Planning and background / 规划与背景

[PaintMan notes](paintman-notes.md) · [Feature plan](paintman-feature-plan.md) · [Gap audit](paintman-gap-audit.md) · [Tool coverage](paintman-tool-coverage.md)

Use [workbench tests](../tests/studio/workbench.cpp) to check interactive behavior and the [CLI tests](../tests/cli.cmake) for file operations. The planning documents describe comparison targets and may refer to other window layouts.

交互行为可查阅[工作台测试](../tests/studio/workbench.cpp)，文件操作可查阅[命令行测试](../tests/cli.cmake)。规划材料列出对照目标，其中的窗口布局可能与工作台不同。
