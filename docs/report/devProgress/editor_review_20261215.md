# 长截图与图片编辑器审查 · 2026-12-15

## 给接手 agent 的任务

在 Windows 仓库 `D:\codes\Nskry` 继续优化 Nscry 长截图和图片编辑器。交接时 HEAD 为 `dbad85b`，**本轮实现、测试和报告都在本地工作区，尚未提交**。先检查 `git status --short`，保留已有改动和未跟踪文件。仅检出该提交会缺少实现。如果只收到这份 Markdown，请确认能访问同一工作区或包含新增文件的副本。项目显示名是 Nscry，路径及测试目标仍可能使用 Nskry。

**优先核实切过笔迹时的 P95 回退。** 已修复项见下文，无需重新实现。性能目标是保留当前内存收益、可编辑性和撤销语义，同时减少可复现的卡顿。下面的优化方向均需先测量，尚未证实是瓶颈。

### 建议顺序

1. **复测切除和历史操作。** 以当前工作区构建作为新对照，保存一份可独立运行的基准程序，再修改代码。交替运行修改前后程序，记录各轮数据和机器负载。重点检查 [EditorStrip::Prepare 和 Swap](../../../src/ui/editor_strip.h) 的点遍历、切口数据分配、连续删除多个图形时的容器移动。补测宽切口、不同位置连续切除和大量文字。仅在可重复的热点上优化。若 P95 差异落在运行波动内，报告波动范围，避免断言根因。
2. **补齐用户可感知的耗时。** 现有基准只测数据处理。分开测 [ConfirmCut、History、Paint 和 CreateRegionBitmap](../../../src/ui/long_image_crop_window.cpp) 的耗时，覆盖缩放、拖动、马赛克跨切口、撤销重做和导出。关注可见区以外的绘制、马赛克逐块取色和高碎片数量下的开销。单独报告峰值与操作后保留内存。
3. **复核长截图采样。** 在 [BeginCapture、Tick、CommitFrame 和 PaintPanel](../../../plugins/nskry-scroll/src/nskry_scroll.cpp) 分开计量屏幕读取、横向转置、帧比较、拼接与预览。对比静止、连续滚动、对齐失败后回到原位置、立即导出。保持首次滚动即拼接、横竖切换、自动滚动、虚拟光标、取消保存后继续编辑等行为。实机测试若需占用鼠标键盘，先通知用户。
4. **维护模块边界。** 窗口只负责交互和绘制。几何与命中放在共用标注引擎，切口数据恢复放在 EditorStrip，图像区段与标注历史同步由 EditorAnnotations 负责。复查切除失败或内存分配异常时两套状态是否仍一致。避免把截图插件绑定到 Core 私有窗口或为不同窗口复制标注算法。

### 交付与验收

- 保持切除前标注可以直接编辑，默认裁剪状态可选中标注，文字编辑与提交后的样式一致，四边中点与四角均可缩放，线段和箭头的两个端点都能在拖动中按下或松开约束键，单个和批量阴影互不干扰。批量去除后一次撤销应恢复原有混合状态。
- 检查切口两侧、边界点、反向切除、完整删除、跨切口画笔及文字。撤销和重做后比较像素，撤销后新建操作应丢弃旧重做分支。不要恢复每次切除复制全部画笔点的实现。
- 复跑下列定向测试，保留原始结果，并说明任何未测项。提交优化结果时附修改前后中位数、P95、额外私有提交及历史操作总耗时，说明取舍，提供最新可启动实例路径。现有测试入口为 `D:\codes\Nskry\build\ui-preview-editor-review\Start-Nscry.cmd`，重新构建不会自动更新该目录。

以下命令适用于本机已配置的 Release Ninja 构建目录，需在已加载 MSVC x64 环境的 PowerShell 中执行。两组输入兼容测试共用 NskryPluginRuntimeTests 可执行目标。

~~~powershell
Set-Location D:\codes\Nskry
C:\msys64\ucrt64\bin\ninja.exe -C build/verify -j 4 Nscry nskry_scroll_package NskryHostPluginUiTests NskryResourceFeatureTests NskryScrollStitchTests NskryScrollVirtualCursorTests NskryPluginRuntimeTests
if ($LASTEXITCODE) { throw 'Release build failed' }
C:\msys64\ucrt64\bin\ctest.exe --test-dir build/verify -R '^Nskry(ScrollStitch|ResourceFeature|HostPluginUi|PluginRuntime|PluginInputV2|PluginLegacyInput|ScrollVirtualCursor)Tests$' --output-on-failure --timeout 45
if ($LASTEXITCODE) { throw 'CTest failed' }
.\build\verify\NskryHostPluginUiTests.exe --capture-editor-preview build\editor-preview-review
~~~

## 审查结论

- **高优先级，已修复**。旧版每次切除都复制整个标注引擎的可见图形。64 次切除在本次画笔负载下额外保留约 65 MiB。现在只保留一个活动图形列表。切口之前的图形不记副本，完全删除的图形转移所有权，受影响的普通形状保留可交换的几何副本。画笔仅记录不能通过反向平移还原的点。连续切除时，已压到起始边界的点无需重复保存。
- **中优先级，已修复**。旧版标注和切除各有一套重做判断，窗口需在删除、文字提交、鼠标释放和阴影修改等路径手工清理历史。现在所有操作按同一条命令历史排序。切除命令由 [EditorStrip](../../../src/ui/editor_strip.h) 实现，[EditorAnnotations](../../../src/ui/editor_annotations.h) 同步像素区段和标注。引擎只接触通用变换接口。新增操作自动清除旧重做分支。
- **中优先级，已修复**。新建线段和箭头可以吸附，编辑端点却丢失约束，尤其是鼠标释放的最后一次更新。[AnnotationEngine](../../../src/ui/annotation/annotation_engine.cpp) 在两个入口共用角度计算，编辑时固定对端并保留抓取偏移。按下或放开配置的约束键会根据原始鼠标坐标更新。移动整条线不会改变角度。批量阴影记录实际变化的索引，同一命令可添加或去除阴影。
- **中优先级，已修复**。[长截图插件](../../../plugins/nskry-scroll/src/nskry_scroll.cpp) 原来每次成功拼接都会复制最近帧，静止后还会重复比较。现在以最近成功帧为默认参照，仅为未对齐帧保留额外数据供重试。回到已接受位置后清除失败状态。采样仍需读取屏幕，本次没有实测整机功耗。
- **低优先级，已修复**。图片编辑器此前构建整条钉图工具栏后丢弃主按钮。现在两者共用 [标注选项生成函数](../../../src/ui/annotation_toolbar_items.h)，分别管理自身布局。马赛克从图像模型的横纵区段分别查询源像素，避免按全部矩形碎片逐个搜索。

## Release x64 实测

[测试代码](../../../tests/editor_cut_benchmark.h) · [各轮数据](editor_cut_20261215.csv)

3840 × 2160 的逻辑画布上绘制 64 条各 2048 点的画笔和 64 个矩形，交替切除 32 组行列，每次 4 像素。每种负载使用 5 个独立进程。各列取 5 次进程结果的中位数。每轮单次耗时的中位数和 P95 分别取排序后的第 32、61 项。私有提交增量取完成 64 次切除后减去初始绘制后的 PrivateUsage。历史耗时为连续撤销 64 次并重做 64 次的总时间。

| 负载 | 版本 | 额外私有提交 MiB | 单次切除中位 ms | 单次切除 P95 ms | 128 步历史总耗时 ms |
| --- | --- | ---: | ---: | ---: | ---: |
| 整体平移 | 基线 | 65.02 | 1.535 | 2.352 | 0.018 |
| 整体平移 | 最终 | 0.90 | 0.453 | 1.427 | 35.596 |
| 切过笔迹 | 基线 | 65.03 | 1.573 | 1.972 | 0.020 |
| 切过笔迹 | 最终 | 1.41 | 0.666 | 2.943 | 31.905 |

CSV 中 delta 为中间版本，切过笔迹仍占 9.70 MiB。最终版本避免重复保存起始边界点。撤销和重做需要重新平移点，单步平均约 0.25–0.28 ms。穿过笔迹时 P95 有回退，五轮 P95 分布在 1.07–4.31 ms，未隔离机器负载。以上只测切除和历史数据处理，不含图像分配、画布重绘、真实鼠标延迟或 PNG 编码。没有移除现有 128 块碎片和 256 次切除历史上限。高密度笔迹覆盖大面积切口仍会增加历史内存。

在已构建 Release 的仓库根目录运行以下命令可复测当前实现。每行输出负载、私有提交增量、中位数、P95 和历史总耗时，单位同 CSV 表头。

~~~powershell
1..5 | ForEach-Object {
    .\build\verify\NskryHostPluginUiTests.exe --measure-editor-cuts shift
    .\build\verify\NskryHostPluginUiTests.exe --measure-editor-cuts cross
}
~~~

## 回归范围

Release 通过 7 组定向 CTest。覆盖长截图拼接、虚拟光标、资源功能、宿主插件界面、插件运行时及新旧输入接口。新增用例检查混合阴影清除和撤销、线段与反向箭头端点、同一切口连续 6 次切除、跨切口画笔、被删除图形顺序、文字缩放、克隆及历史分支恢复。额外生成深浅色编辑器预览。未执行全量 CTest。
