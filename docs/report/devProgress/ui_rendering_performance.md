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

## 全进程显示帧重放

同一 ETL 去掉 PID 过滤后，PresentMon 导出 4,357 行，其中 2,694 行属于 xperf 调度表中的 DWM PID 36584。另三个 PID 分属 ChatGPT、Wallpaper Engine 和 Discord。Settings PID 41112 仍为零行。DWM 输出有显示时间，但首条包含 Settings 的 `PROCESS_ATTRIBUTION` 没有输出帧的唯一关联键。邻近两个 DWM Present 的开始时点分别落在该归属事件之前和之后，采用时间邻近匹配会得到不同结果。181.19 ms 继续保留为合成观测。物理显示首帧需在同一轮用可与请求对时的外部屏幕采样确认。重放数据位于 `phase8-render-admin-short/presents-all-relative.csv`。

按同一个 DWM 线程的帧调度区间重放，首个 Settings 合成归属紧跟帧周期 **12481379** 的结束事件，二者只差 22 μs。该周期的 `SCHEDULE_PRESENT` 区间内只有一条带显示时间的成功 Present，其显示估计为开窗后 **185.53 ms**。这条关联依赖 DWM 线程和调度区间。确认这帧包含可识别的 Settings 像素仍需同轮画面证据。运行 `python -B tools/analyze_settings_first_composition.py build/ui-architecture/phase8-render-admin-short` 可重现。

又用 DXGI Desktop Duplication 做了五次独立开窗。请求与桌面帧使用同一 QPC 时基，先启动抓取，再发开窗请求。确认前台窗口 PID 为本轮 Settings 子进程后，只记录客户区网格哈希、画面是否均一及 `AccumulatedFrames`。首个满足条件的非均一画面为 129.95–154.70 ms，中位数 152.51 ms，五个首个样本的 `AccumulatedFrames` 均为 1。最终稳定签名为 379.83–519.91 ms，中位数 396.42 ms。追踪中其他时点可出现合并桌面更新。数值描述本轮捕获的桌面图像，旧 ETL 的 DWM 候选时点来自另一轮。原始 CSV 位于 `build/ui-architecture/phase8-desktop-duplication-frames`。 [DXGI 桌面帧时戳与合并规则](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_2/ns-dxgi1_2-dxgi_outdupl_frame_info)

在 x64 MSVC 开发环境从仓库根目录构建并复测。

```powershell
$d = 'build/ui-architecture'
cl /nologo /std:c++20 /EHsc /O2 /DUNICODE /D_UNICODE /DNOMINMAX tools/settings_desktop_frames.cpp `
    "/Fo$d/settings_desktop_frames.obj" "/Fe$d/settings-desktop-frames.exe" `
    /link d3d11.lib dxgi.lib user32.lib windowsapp.lib
& tools/measure_settings_desktop_frames.ps1 -Executable "$d/settings-fixture-release-binary-acl/Nskry.exe" `
    -FrameProbe "$d/settings-desktop-frames.exe" -OutputDirectory "$d/desktop-duplication-replay"
```

同轮短 WPR 加 `-FrameProbe` 后，Desktop Duplication 与 PresentMon 的 QPC、ETL 相对时间有唯一共同原点。零丢失轮中，前台 Settings 客户区首次非均一为 131.70 ms，最终连续签名始于 418.12 ms。DWM 首次归属在 157.83 ms，其所在帧周期内有两条成功显示的 DWM Present，PresentMon 两条记录也没有可区分的 PresentId。该轮排除了跨轮时钟和运行差异，仍无法由首个 DWM 归属周期唯一确定面板上的 Settings 首帧。系统未发现可用相机，面板光学测量未执行。原始数据在 `build/ui-architecture/phase8-desktop-duplication-etw`。使用带 `--qpc_time --v1_metrics` 的 PresentMon 输出作为 `presents-all-relative.csv` 复算。

## 等长空闲窗口试跑

同一隔离 Core 的仅 Core 窗口为 45.030 秒，Settings 最小化窗口为 45.014 秒。`CPU.Light` 追踪全长 105.865 秒，运行正常退出，事件与缓冲区均零丢失。解析器要求同一 PID/TID 依次观察到切出时为 Waiting、`ReadyThread/Unwait`、随后上 CPU，并合并同一次等待内的重复就绪通知。跨窗口边界未闭合的序列排除。

| 窗口 | Core 已验证唤醒 | Settings 已验证唤醒 |
|---|---:|---:|
| 仅 Core | 0 | |
| Settings 最小化 | 0 | 5,724（127.16 次/秒） |

Settings 中两个线程各贡献 2,854 次，合计 99.72%。ETL 的 `T-Start` 将两者的入口均映射到 NVIDIA 用户态图形驱动 `nvwgf2umx.dll` 的同一地址。追踪确认了活跃线程所属模块。唤醒计数与实际能耗需分别验证。原始路径为 `build/ui-architecture/phase8-idle-minimized-smoke`，其中 `idle-wakeup-threads.csv` 保留 TID、等待原因及令其就绪的 PID。

管理员桌面使用 `-IdleSeconds` 指定每个等长观测窗，`-IdleState` 可选 `Focused`、`Unfocused` 或 `Minimized`。默认仅启用 `CPU.Light`，`-IdlePower` 附加 `Power.Light`。采样器记录实际窗口状态，发生变化时停止该对照。脚本结束后核对 xperf 丢失统计，再计算唤醒率。

前台和非前台状态各通过一次 15 秒采样器试跑，状态全程符合预期，Settings 正常退出。这两轮只验证状态切换和计时，原始数据见 `idle-state-smoke-Focused` 和 `idle-state-smoke-Unfocused`。

```powershell
$d = 'build/ui-architecture'
& tools/trace_settings_rendering.ps1 -Executable "$d/settings-fixture-release-2e98e1c/bin/Nskry.exe" `
    -BuildCommit 2e98e1c -OutputDirectory "$d/idle-minimized-replay" -IdleSeconds 120 -IdleState Minimized `
    -PluginDirectories 'build/verify-translation/plugins/nskry-scroll/package','build/verify-translation/plugins/nskry-record/package'
python -B tools/analyze_settings_idle.py "$d/idle-minimized-replay"
```

## 120 秒窗口的电源复测

用 `CPU.Light` 和 `Power.Light` 复测同一原版，两个阶段各约 120.016 秒。ETL 全长 256.13 秒，事件与缓冲区均零丢失。Core 在两个窗口均为 0 次已验证唤醒。最小化 Settings 共 15,249 次（127.06 次/秒）。另两个映射到同一 NVIDIA 驱动入口的线程各贡献 7,599 次，共 99.67%，与 45 秒轮相符。对 E3 的间隔记录保留完整落入观测窗的两个约 60 秒桶。开始前与开窗转换期间的桶含前序活动，均排除。

| 完整桶 | Core `CpuEnergy` | Settings `CpuEnergy` | Settings `GpuEnergy` | CPU package RAPL `EmiEnergy` |
|---|---:|---:|---:|---:|
| 仅 Core，59.997 秒 | 2 | 无记录 | 无记录 | 1,653,943 |
| Settings 最小化，59.998 秒 | 2 | 525 | 0 | 1,940,904 |

表内保留事件字段原值。应用数据按被测可执行文件路径归属，为 E3 估算。CPU package 读数包含整机在该处理器封装上的活动。本轮每阶段只有一个完整桶，CPU package 差值还混有桌面背景负载和顺序效应。长时、交替能耗对照仍待重复。 [E3 按应用估算](https://learn.microsoft.com/en-us/dotnet/api/microsoft.windows.eventtracing.powertracesourceextensions.useenergyestimationdata?view=trace-processor-dotnet-1.0)

```powershell
$r = 'build/ui-architecture/phase8-idle-minimized-power-120'
xperf -i "$r/settings.etl" -o "$r/power-events.csv" -a dumper -add_fieldnames `
    -provider '{DDCC3826-A68A-4E0D-BCFD-9C06C27C6948}' '{59819D0A-ADAF-46B2-8D7C-990BC39C7C15}'
```

## 关窗前后的 180 秒对照

在修复版 Core 与原 Settings 二进制上，加 `-IdleAfterClose` 采集仅 Core、最小化 Settings、关窗后仅 Core 三个各 180 秒的窗口。Settings 正常退出，ETL 全长 556.57 秒，零丢失。每个窗口保留两个完整的约 60 秒 E3 记录，避免把开窗和关窗活动计入空闲段。下表保留事件字段原值。

三个窗口的 Core 已验证唤醒分别为 0、4、46 次。关窗后 44 次集中在同一个等待工作队列的 Core 线程，由同一外部 PID 令其就绪。最小化 Settings 记录 22,874 次（127.07 次/秒），第三次复现了此前的频率。

| 窗口 | Core `CpuEnergy` | Settings `CpuEnergy` | CPU package `EmiEnergy` |
|---|---|---|---|
| 开窗前 | 1、无记录 | 无记录 | 1,539,771、1,398,953 |
| Settings 最小化 | 无记录、6 | 504、515 | 1,697,906、1,849,240 |
| 关窗后 | 2、5 | 无记录 | 1,594,225、1,678,083 |

两个最小化桶的 Settings `GpuEnergy` 均为 0。最小化时 CPU package 均值比前后两段基线的合并均值高 14.2%，开窗前与关窗后的基线均值本身也相差 11.4%。该相对差值包含整台机器在 CPU package 上的活动，仍需多轮交替对照才能估计 Settings 引起的长时增量。原始目录为 `build/ui-architecture/phase8-idle-bracket-180`。运行 `python -B tools/analyze_settings_idle.py build/ui-architecture/phase8-idle-bracket-180 --energy-only` 可导出窗口内的 E3 记录。

## 反序 180 秒对照

使用同一修复版 Core、Settings 二进制和插件目录，追加 `-IdleSettingsFirst -IdleAfterClose`，先采最小化 Settings，再采同一 Core 关窗后空闲。两段各 180 秒，ETL 全长 377.10 秒，事件与缓冲区均零丢失。E3 在最小化窗口保留 59.998、12.705、47.299 秒三条完整记录，关窗后保留 59.993、60.000 秒两条。按时长归一，最小化时 CPU package `EmiEnergy` 为每秒 27,887，关窗后为 28,415，差值为 **−1.86%**。前后基线夹住最小化的上一轮为 +14.2%，两轮 CPU package 的方向相反。E3 按 Settings 路径估算的 `CpuEnergy` 则复现为每秒 8.57，上一轮为 8.49。事件字段原值见 `build/ui-architecture/phase8-idle-reversed-180/idle-energy.csv`。本机已取得可重复的应用 CPU 能耗估算。整机 CPU package 的边际差值仍受背景负载和执行顺序影响。

该轮 Settings 最小化记录 23,112 次已验证唤醒（128.39 次/秒），Core 在最小化期间为 0 次，关窗后为 2 次。与正序的 127.07 次/秒相近。

## 各 10 分钟的长时能耗对照

用 `-IdleEnergyOnly -IdleSeconds 600 -IdleState Minimized` 采集仅 Core 和 Settings 最小化，在同一 Core 中各保留 10 分钟。Settings 正常退出。ETL 为 20 分 17 秒，事件与缓冲区均零丢失。两个窗口各有约 540 秒的完整 CPU package 记录，按各自时长归一。

| 窗口 | 完整 CPU package 记录数 | CPU package `EmiEnergy` 每秒 | Settings `CpuEnergy` 每秒 |
|---|---:|---:|---:|
| 仅 Core | 10 | 26,057.01 | 无进程 |
| Settings 最小化 | 10 | 26,745.77 | 8.86 |

最小化段 CPU package 比本轮单侧基线高 2.64%。此前两轮为 +14.2% 和 −1.86%。Settings 按可执行文件路径归属的 CPU 能耗估算本轮为 8.86，接近两次短轮的 8.49、8.57，Settings 的 `GpuEnergy` 各记录均为 0。应用列为 E3 估算，CPU package 列含整机背景活动，表中均保留 ETW 字段原始数值尺度。数据见 `build/ui-architecture/phase8-idle-energy-600`。
