# Settings 长会话 CPU 和 GPU 采样

第一轮为默认堆、隔离设置、按需插件元数据场景。30 分钟观测使用 5 秒进程采样，并另外测量操作前后的累计 CPU 时间变化。GPU 通过 Windows 性能计数器按 PID 和引擎实例采样。 [复现方法](ui_performance_execution.md)

| 30 分钟 Settings 状态 | CPU 使用率 P95（单逻辑处理器） | 3D 引擎中位数／最大值 |
|---|---:|---:|
| 前台空闲 | 0.313% | 0%／0.024% |
| 非前台空闲 | 0.312% | 0%／0.046% |
| 最小化 | 0.314% | 0%／0% |

三种空闲态 CPU 中位数均为 0%。最小化时专用 GPU 内存中位数为 43.79 MiB，共享 GPU 内存为 4.74 MiB，仍有显存占用。30 分钟记录包括两个 GPU 计数不可用的采样点。Core 无 GPU 实例的样本单独保留，不能将实例缺失填成 0%。

数据在 `build/ui-architecture/phase3-session-30m-2e98e1c` 的 `long-session.csv`、`long-actions-cpu.csv`、`gpu.csv` 和 `session-summary.json`。GPU 点样本不能判定有无短促渲染峰值，首帧、上下文切换、周期唤醒、合成轨迹和能耗尚无独立数据。
