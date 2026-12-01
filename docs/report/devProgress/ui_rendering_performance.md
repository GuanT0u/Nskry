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
