# UI 性能测试执行计划

执行依据为 [下一阶段规范](../../nskry_ui_performance_optimization.md)。产品基线为 `2e98e1c`，`6970d7a` 增加上一阶段测量工具和报告。保留 Core 与 WinUI 3 设置进程边界，插件能力、界面功能和效果参与回归。

| 顺序 | 工作、采集与交付 |
|---|---|
| 1 | 使用相同 SDK、Release x64、应用本地部署、DPI 和窗口几何，建立 L0–L4。L0 空白、L1 主题及窗口效果、L2 当前导航容器、L3 简化四页、L4 真正设置。复用进程采样和启动应答，另记录 CPU、线程、首帧及按 PID 归属的 GPU。窗口就绪时间和首帧分别报告。补入 `ui_performance_baseline.md`。 |
| 2 | 用现有默认堆和 Segment Heap 样板先跑未优化的 L4 导航基线。通过 PE manifest 和独立诊断确认堆行为。随后交替复测启动、快捷键编辑、长会话与关闭，分别汇总中位数、P95、最大值及批次差异。结果写入 `ui_heap_comparison.md`。 |
| 3 | 复用 `measure_settings_resources.ps1 -FourPageLoops 250`，各会话连续切换 1000 次。与上一轮 30 圈比较，按相同页面求预热后斜率，再运行有节奏的 30/60 分钟会话，加入滚动、快捷键编辑、保存、插件信息、最小化、失焦和静置。记录到 `ui_navigation_stress.md`。 |
| 4 | 在同一个 Core 内持续至少 100 次开关，保留 1/5/30 秒采样及冷态、首开后、预热后区间。PSS 和分配栈只在独立诊断轮采集，核查第 1/10/100 次和 1000 次切页后的资源。输出 `core_resource_attribution.md`。 |
| 5–7 | 从切页曲线选复现场景。当前 `SettingsApp::Render` 复用页面主体，但每次重建外层 ScrollViewer 和操作区。快捷键页建立整页控件。这两处先用页级数据、控件数和分配栈验证。Core 侧对照 Session 的 Job、命名管道、重叠 I/O、线程及缓冲区所有权。只有能够指出实际开销来源时才逐项改动。 |
| 8 | 用独立 Trace 测空闲、失焦、最小化、交互和效果场景的 CPU 时间、唤醒、上下文切换、GPU 引擎和显存。系统权限或工具缺项单列，记录到 `ui_rendering_performance.md`。 |
| 9 | 使用隔离的默认安装配置、真实热键与真实插件跑截图、OCR、翻译、长截图、录屏及设置并行回归。逐项保留前后样本及功能结果，填写 `ui_optimization_report.md` 和 `ui_performance_summary.md`。 |

先行的 L4 导航采样与框架基准准备可并行，避免在长测期间修改产品源码。所有候选都与同构建条件、同协议的基线比较。Settings 的 70 MiB 私有提交和 30 MiB 私有工作集分别检查，运行中开销和关闭回收分别判断。没有基线或证据不足的项目保持未验收。

## 第一轮复现

使用正常 Windows 桌面和已构建的 x64 生命周期测试宿主。FrameworkProbe 与设置程序使用同一个 MSBuild 项目和 Windows App SDK 依赖，通过隔离目录构建。L0–L3 复用与 L4 相同的 Core 命名管道启动及就绪应答。就绪样本反映窗口激活、握手及 Core 处理时间。

```powershell
MSBuild src/settings-poc/Nskry.Settings.vcxproj /p:Configuration=Release,Platform=x64,SettingsHeap=FrameworkProbe
$r = 'build/ui-architecture/winui-poc'
& tools/measure_settings_framework.ps1 `
    -TestHost build/verify-translation/NskryInputSettingsTests.exe `
    -FrameworkProbe "$r/FrameworkProbe/settings-poc/Nskry.Settings.exe" `
    -Settings "$r/Default-feature-parity/settings-poc/Nskry.Settings.exe" `
    -OutputDirectory build/ui-architecture/framework-replay
```

复用资源回收报告的测试 Core 和插件配置，分别在其目录旁放置默认堆和 Segment 的 `settings-poc` 产物。各组以 `-BatchOrder WinUI -RoundsPerBatch 1 -BaselineSeconds 15 -FourPageLoops 250 -FixtureOpenCommand` 运行 `tools/measure_settings_resources.ps1`，指定各自的目标和输出路径。后续采样的 `Threads` 为线程数，`CpuTime100ns` 为进程累计用户态和内核态 CPU 时间，换算为区间使用率时先按实际时间作差。

## 100 次回收与真实节奏长会话

以下命令必须串行执行，一个 Windows 会话内只运行一个 Core。三轮各使用独立配置。第一轮使用同一个 Core 连续开关 100 次，保留关闭后 1、5、30 秒的样本。长会话每 5 秒采样一次，每两分钟按计划进入外观、快捷键和插件页，验证本地撤销快捷键写回，随后最小化、恢复和空闲。样本按窗口实际是否在前台区分空闲状态。GPU 输出保留按 PID 的引擎和显存实例，计数缺失单独记录。

```powershell
$d = 'build/ui-architecture'
$common = @{
    Executable = "$d/settings-fixture-release-2e98e1c/bin/Nskry.exe"
    BuildCommit = '2e98e1c'
    PluginDirectories = @(
        'build/verify-translation/plugins/nskry-scroll/package'
        'build/verify-translation/plugins/nskry-record/package'
    )
    FixtureOpenCommand = $true
    BatchOrder = 'WinUI'
    FourPageLoops = 0
}
& tools/measure_settings_resources.ps1 @common -RoundsPerBatch 100 -BaselineSeconds 90 -OutputDirectory "$d/core-100-replay"
python tools/summarize_settings_resources.py "$d/core-100-replay"
foreach ($seconds in 1800, 3600) {
    $run = "$d/session-$seconds-replay"
    & tools/measure_settings_resources.ps1 @common -RoundsPerBatch 1 -BaselineSeconds 15 `
        -LongSessionSeconds $seconds -GpuCounters -OutputDirectory $run
    python tools/summarize_settings_session.py $run
}
```

在需要保留第 1／10／100 轮句柄对象明细的批次，把以下两个参数附到 100 轮命令。每个检查点保存开窗前、窗口稳定及关闭后的句柄表。内存和计数样本先于旁路快照写入。

```powershell
-HandleInventoryExecutable "$d/settings_handle_inventory.exe" -HandleInventoryRounds 1,10,100
```

长会话以实际关闭结果、进程身份及样本完整性检查验收。CPU 计为一个逻辑处理器的百分比，较迟的样本单独统计。GPU 引擎百分比按实例报告，不累加跨引擎百分比。计数器时点不能代替 ETW 的唤醒、上下文切换和合成轨迹。长会话里只读取插件元数据，实际插件执行与并发由真实场景回归单独验收。

可用相同构建拆分长会话负载。下列三组应保持相同窗口和桌面环境，每组用新进程、独立配置，关闭 GPU 计数以减少额外采样开销。

```powershell
foreach ($workload in 'Idle', 'Navigation', 'Save') {
    $run = "$d/attribution-$workload-replay"
    & tools/measure_settings_resources.ps1 @common -RoundsPerBatch 1 -BaselineSeconds 15 `
        -CloseSampleSeconds 5 -LongSessionSeconds 720 -LongSessionWorkload $workload -OutputDirectory $run
    python tools/summarize_settings_session.py $run
}
```

`Idle` 停留在常规页，`Navigation` 切四页并滚动，`Save` 停在快捷键页并周期切换、写回撤销键。每个周期 120 秒，内存对照使用第 4–8 分钟和第 8–12 分钟中位数。该实验能检验几种负载各自是否复现增长，无法提供内存分配调用栈。

地址空间归因单独运行。用 Visual Studio x64 命令环境构建只读快照工具，然后运行 12 分钟的 `Save` 组并采集 PSS 区域：

```powershell
cl.exe /nologo /std:c++20 /EHsc /W4 /Fo:build/settings_region_inventory.obj `
    /Fe:build/settings_region_inventory.exe tools/settings_handle_inventory.cpp
$run = "$d/save-address-space-replay"
& tools/measure_settings_resources.ps1 @common -RoundsPerBatch 1 -BaselineSeconds 0 `
    -CloseSampleSeconds 5 -LongSessionSeconds 720 -LongSessionWorkload Save `
    -HandleInventoryExecutable build/settings_region_inventory.exe -LongSessionRegionInventory -OutputDirectory $run
python tools/summarize_settings_session.py $run
```

记录第 0、240、480、600 秒的已提交区域。比较时分开列出私有、映射、映像，私有区域按分配基址比较。基址可被重用，PSS 数字用于定位地址空间变化，不能当作存活对象数量或分配栈。

堆长会话 A/B 使用同一运行目录的默认堆和只修改嵌入 manifest 的 Segment Heap 副本。按 [堆对照](ui_heap_comparison.md) 生成副本并核对 SHA-256。每组传入对应 `Nskry.exe` 和独立输出目录，重复运行 `-LongSessionSeconds 1800 -LongSessionWorkload Mixed -GpuCounters`。两轮分别保留前台状态、计数缺失和采样时间误差。独立构建的旧批次另外保留，它按 Segment、默认堆顺序运行，且代码区哈希不同。

```powershell
foreach ($variant in 'default', 'segment', 'segment-reverse', 'default-reverse') {
    $heapCore = if ($variant -like 'default*') { $common.Executable } else { "$segment/Nskry.exe" }
    $run = "$d/session-$variant-heap-replay"
    & tools/measure_settings_resources.ps1 @common -Executable $heapCore `
        -RoundsPerBatch 1 -BaselineSeconds 15 -LongSessionSeconds 1800 `
        -LongSessionWorkload Mixed -GpuCounters -OutputDirectory $run
    python tools/summarize_settings_session.py $run
}
```

启动长测前确认日常 Core 已退出，使用普通交互式桌面权限。如果设置窗口回退到 Win32，保留该批日志，单独新建一个输出目录重试。

使用 Windows SDK 的 x64 CDB 另开诊断轮，避免在计时会话中附加调试器。对两个实际 Settings 产物分别运行：

```powershell
$testHost = 'build/verify-translation/NskryInputSettingsTests.exe'
& tools/inspect_settings_heap.ps1 -TestHost $testHost -Settings "$segment/settings-poc/Nskry.Settings.exe" `
    -Debugger $cdb -OutputDirectory "$d/heap-diagnostic-segment-replay"
```

用 `_PEB.ProcessHeap` 的地址匹配 `!heap` 同一地址的类型。进程可能同时有几种堆，仅看到某个 Segment Heap 实例无法确认默认堆。 [Microsoft 的堆调试命令](https://learn.microsoft.com/en-us/windows-hardware/drivers/debuggercmds/-heap)

同桌面并行回归先在解锁桌面运行下列测试，然后在第二个 PowerShell 会话启动 90 秒的 `Idle` 组。待该组写出首条 Settings 进程采样，在原会话重跑同一组测试。记录 CTest 起止 UTC 时间并比对 Settings 进程采样。

```powershell
$tests = '^(NskryMonitorFrameTests|NskryOcrWorkflow|NskryOcrTranslationIntegrationTests|NskryTranslationOfflineTests|NskryScrollVirtualCursorTests|NskryRecordCaptureTests)$'
ctest --test-dir build/verify-translation -R $tests --output-on-failure
# 第二个 PowerShell 会话使用上面的 $common
& tools/measure_settings_resources.ps1 @common -RoundsPerBatch 1 -BaselineSeconds 0 `
    -CloseSampleSeconds 5 -LongSessionSeconds 90 -LongSessionWorkload Idle -OutputDirectory "$d/concurrent-replay"
```

生产 Core 的截图验证使用原版可执行文件及旁边的默认堆 Settings 产物，依次从未开设置及设置已打开的同一个截图入口调用。脚本通过隔离热键进入框选，截图目标为固定颜色测试窗口，检查 PNG 的尺寸和像素。Settings 始终作为被测 Core 的子进程核验。该场景需要解锁桌面，运行中会切换窗口焦点。

```powershell
& tools/test_settings_capture_concurrency.ps1 -Executable "$d/winui-poc/Default-feature-parity/Nskry.exe" `
    -OutputDirectory "$d/production-capture-replay"
```

同实例本地 OCR 对照给两组隔离配置安装并启用同一份文字提取和 Provider 包。脚本验证两个工作流后的子进程仍属于本组 Core，并读取实际 OCR 结果窗口。

```powershell
& tools/test_settings_capture_concurrency.ps1 -Executable "$d/winui-poc/Default-feature-parity/Nskry.exe" `
    -OutputDirectory "$d/production-ocr-replay" -PluginDirectories @(
        'build/verify-translation/plugins/nskry-ocr/package'
        'build/verify-translation/plugins/nskry-ocr-provider/package'
    )
```

插件并发复测分别运行三个用例，避免其他插件参与。翻译使用已准备好的离线语言包。如果 Windows 用户已设置离线包路径，脚本要求参数与该路径一致，同时检查引擎为离线，保持现有偏好。

```powershell
$base = 'build/verify-translation/plugins'
$core = "$d/winui-poc/Default-feature-parity/Nskry.exe"
foreach ($feature in 'scroll', 'record') {
    & tools/test_settings_capture_concurrency.ps1 -Executable $core -OutputDirectory "$d/production-$feature-replay" `
        -PluginDirectories "$base/nskry-$feature/package"
}
& tools/test_settings_capture_concurrency.ps1 -Executable $core -OutputDirectory "$d/production-translation-replay" `
    -PluginDirectories @("$base/nskry-translate/package", "$base/nskry-ocr/package", "$base/nskry-ocr-provider/package") `
    -OfflineLanguagePacks 'build/translate-languages'
foreach ($mode in 'baseline', 'settings-open') {
    $file = "$d/production-record-replay/$mode/recording.mp4"
    ffprobe -v error -count_frames -select_streams v:0 -show_entries stream=codec_name,width,height,nb_read_frames,duration -of json $file
    ffmpeg -v error -xerror -i $file -map 0:v:0 -f null NUL
}
```

### 生产 Core 多轮交互计时

关闭日常 Nskry，并保持桌面解锁且无全屏应用挡住测试窗口。每轮分别新起两个隔离 Core，交替安排无设置、设置打开的先后顺序。两组使用相同构建、插件和测试图案。计时每 50 ms 检查一次是否达到各步骤终点，报告中位数、P95、最大值以及同轮差值中位数。窗口出现指标是脚本观察到窗口的时点，首帧与合成由独立追踪验收。中途失败时保留已经写出的原始行，汇总工具要求每个已观察到的步骤都有完整配对。

```powershell
$packs = (Get-ItemProperty 'HKCU:/Software/Nskry/Plugins/nskry-translate' -ErrorAction SilentlyContinue).ModelRoot
if (!$packs) { $packs = 'build/translate-languages' }
foreach ($feature in 'scroll', 'record', 'ocr', 'translate') {
    $plugins = @("$base/nskry-$feature/package")
    $extra = @{}
    if ($feature -in 'ocr', 'translate') { $plugins += "$base/nskry-ocr-provider/package" }
    if ($feature -eq 'translate') {
        $plugins += "$base/nskry-ocr/package"
        $extra.OfflineLanguagePacks = $packs
    }
    $run = "$d/production-interaction-$feature-replay"
    & tools/test_settings_capture_concurrency.ps1 -Executable $core -OutputDirectory $run `
        -PluginDirectories $plugins -Rounds 12 @extra
    python tools/summarize_capture_latency.py "$run/timing.csv" --rounds 12
}
```
