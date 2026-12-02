# Settings 长会话 CPU 和 GPU 采样

第一轮为默认堆、隔离设置、按需插件元数据场景。30 分钟观测使用 5 秒进程采样，并另外测量操作前后的累计 CPU 时间变化。GPU 通过 Windows 性能计数器按 PID 和引擎实例采样。 [复现方法](ui_performance_execution.md)

| 30 分钟 Settings 状态 | CPU 使用率 P95（单逻辑处理器） | 3D 引擎中位数／最大值 |
|---|---:|---:|
| 前台空闲 | 0.313% | 0%／0.024% |
| 非前台空闲 | 0.312% | 0%／0.046% |
| 最小化 | 0.314% | 0%／0% |

三种空闲态 CPU 中位数均为 0%。最小化时专用 GPU 内存中位数为 43.79 MiB，共享 GPU 内存为 4.74 MiB，仍有显存占用。30 分钟记录包括两个 GPU 计数不可用的采样点。Core 无 GPU 实例的样本单独保留，不能将实例缺失填成 0%。

数据在 `build/ui-architecture/phase3-session-30m-2e98e1c` 的 `long-session.csv`、`long-actions-cpu.csv`、`gpu.csv` 和 `session-summary.json`。GPU 点样本不能判定有无短促渲染峰值，首帧、上下文切换、周期唤醒、合成轨迹和能耗尚无独立数据。

60 分钟轮没有前台空闲样本。后台空闲和最小化的 CPU 中位数都是 0%，P95 分别为 0.313% 和 0.486%。这两态的 3D 引擎 P95 均为 0%，最大值分别为 0.0146% 和 0%。两态专用及共享 GPU 内存中位数均约为 41.88 MiB 和 4.41 MiB。原始路径为 `build/ui-architecture/phase3-session-60m-2e98e1c`。

独立尝试启动 WPR 的 CPU、GPU 与 DesktopComposition 记录时，Windows 返回 `0xc5585011`，无法启用系统性能分析策略，未生成 ETL。原始错误在 `build/ui-architecture/phase8-render-trace-2e98e1c/start.log`。当前前台状态也由 LockApp 占用。60 分钟数据适用于其实际非前台及最小化状态，前台状态以 30 分钟轮已有样本为准。

随后在正常交互桌面权限下复测。确认 WPR 没有已有会话后，执行 `wpr -start CPU -start GPU -start DesktopComposition -filemode`，仍返回 `0xc5585011`，未生成 ETL。此次令牌缺少系统性能分析权限。错误与启动前状态保存在 `build/ui-architecture/phase8-render-trace-interactive-2e98e1c`。首帧、调度、合成和能耗保留为证据不足。

在具备系统性能分析权限的同一交互桌面中，可使用下列命令采集单独的 120 秒诊断轮。确认日常 Core 及其他测试轮已退出。脚本记录 WPR 启动和停止结果，并且只在确认无已有追踪且本次启动成功后停止记录。

```powershell
$d = 'build/ui-architecture'
& tools/trace_settings_rendering.ps1 -Executable "$d/settings-fixture-release-2e98e1c/bin/Nskry.exe" `
    -BuildCommit 2e98e1c -OutputDirectory "$d/render-admin-replay" `
    -PluginDirectories 'build/verify-translation/plugins/nskry-scroll/package','build/verify-translation/plugins/nskry-record/package'
```

100 轮复测结束后，用同一个追踪脚本重新尝试启动记录。WPR 仍返回 `0xc5585011`，没有生成 ETL。此次证据位于 `build/ui-architecture/phase8-render-privilege-recheck/start.log`。

## 独立桌面采样

在同一个 Core 构建、相同的隔离常规页配置下，交替运行 Win32／WinUI 12 对。脚本在测试窗口覆盖客户端采样点时读取屏幕，只写入像素网格哈希与时间戳。下表为请求开窗到观测点的中位数／P95／最大值，单位 ms。

| 观测点 | Win32 | WinUI |
|---|---:|---:|
| 非均一的客户端采样 | 194.15／335.70／408.09 | 163.35／230.46／273.83 |
| 最终客户端签名开始持续出现 | 879.75／1278.01／1480.76 | 418.07／561.70／594.95 |
| Preview 标题可见 | 无对应标题 | 174.43／217.93／253.86 |

WinUI 的最终客户端签名比 Preview 标题晚约 246.40 ms（同轮差值中位数）。真实采样间隔中位数分别为 28.30 和 33.64 ms。屏幕网格只能反映本轮采样区域的外观变化，不能判定应用首次提交的帧、物理显示时刻或未采样区域。两个前端的窗口发现方式和首屏内容也存在差异。原始样本和构建哈希见 `build/ui-architecture/phase8-visible-pairs-2`。

```powershell
$d = 'build/ui-architecture'
& tools/measure_settings_visible.ps1 -Executable "$d/settings-fixture-release-2e98e1c/bin/Nskry.exe" `
    -OutputDirectory "$d/phase8-visible-replay" -Pairs 12
```

普通桌面权限下另用 Logman 单独试开 DWM-Core 和 DXGI 追踪，两项均返回访问被拒绝（`0x80070005`）。证据见 `build/ui-architecture/phase8-provider-access`。 [Windows ETW 会话权限](https://learn.microsoft.com/en-us/windows/win32/api/evntrace/nf-evntrace-starttracew)

## 管理员追踪

获得临时管理员权限后，WPR 成功开启 CPU、GPU 和 DesktopComposition 三组详细记录。Settings PID 38264 正常退出，生成约 6.07 GiB ETL。WPR 和 xperf 都报告丢失 120018051 条事件，详细批次无法用于比较首帧或调度计数。日志及原始文件见 `build/ui-architecture/phase8-render-admin-confirmed`。提供 `-Short` 模式以 CPU.Light 和 DesktopComposition.Light 录制一次开窗、四页切换和关闭，减少采集时间及事件量。

轻量重测得到 20.59 秒、360 MiB ETL。xperf 确认 **0 个丢失缓冲区、0 条丢失事件**。Settings PID 41112 完成四页切换、上下滚动，196.63 ms 正常退出。以记录中的 `OpenRequestUtc` 和追踪起始时间对齐首个事件。

| 开窗后的首个观测 | 时间 |
|---|---:|
| Settings DirectComposition 创建设备 | 131.65 ms |
| DWM 打开该进程的合成通道 | 137.03 ms |
| DWM 绘制上下文归属该进程 | 174.97 ms |
| DWM 将该进程列入 `CompositorRendered` | 181.19 ms |
| 首个 Settings DirectComposition `DEVICE_COMMIT` 采样事件 | 196.37 ms |
| 脚本发现 Preview 窗口 | 229.64 ms |

上下文切换统计中，Core 累计 CPU 时间 61.92 ms，Settings 为 1242.75 ms，DWM 整进程为 4239.19 ms。开窗请求到 Preview 窗口发现区间内，按 xperf 的线程与 PID 对照数得 Core 32、Settings 913 条 `ReadyThread` 事件，未去重为实际唤醒次数。DWM 整体消耗包含桌面其他应用。该短轮用于验证开窗和切页，空闲唤醒频率与能耗仍需独立长观测。PresentMon 2.6.0 未产出该 PID 的应用帧 CSV，181.19 ms 是合成里程碑，物理显示首帧仍无可验证时点。 [PresentMon 指标定义](https://github.com/GameTechDev/PresentMon/blob/main/README-CaptureApplication.md)

原始 ETL、标准化调度表、合成事件及负载记录见 `build/ui-architecture/phase8-render-admin-short`。复现时在前述采集命令附加 `-Short`，用以下命令离线分析。时间范围以 trace 起点后的微秒为单位，本轮使用 10.70 到 15.40 秒。复测按自己的请求时间调整范围，使用本轮 `rounds.csv` 中的 Settings PID。

```powershell
$r = 'build/ui-architecture/phase8-render-admin-short'
$etl = "$r/settings.etl"
xperf -i $etl -o "$r/trace-stats.txt" -a tracestats
xperf -i $etl -o "$r/scheduling.txt" -a cswitch -process -thread
xperf -i $etl -o "$r/readythread.txt" -a readythread -list -range 10700000 15400000
xperf -i $etl -o "$r/composition-events.csv" -a dumper -range 10700000 15400000 `
    -provider '{9E9BBA3C-2E38-40CB-99F4-9E8281425164}' '{C44219D0-F344-11DF-A5E2-B307DFD72085}' -add_fieldnames
$settingsPid = (Import-Csv "$r/workload/rounds.csv")[0].SettingsPID
$presentMon = "build/ui-architecture/phase8-render-admin-confirmed/PresentMon-2.6.0-x64.exe"
& $presentMon --etl_file $etl --process_id $settingsPid --no_track_input --date_time `
    --v1_metrics --output_file "$r/presents.csv" --no_console_stats
```
