# UI 性能阶段结论

默认堆设置已完成 100 次独立进程开关和 30／60 分钟长会话。100 次开关全部正常退出。Core 稳定保留 196 个句柄，首次开窗前为 182 个。100 轮私有提交轻微上移，尚无第二个相同规模批次或分配栈归因。 [Core 资源归因](core_resource_attribution.md)

默认堆 Settings 长会话的两个等工作负载窗口，私有提交分别增加 3.00 MiB 和 14.13 MiB。两轮均正常退出。需要靠拆分静置、切页与周期写回来判断增长来源，再对候选做有针对性的复测。导航外层控件复用实验已撤回。 [导航与长会话](ui_navigation_stress.md) · [优化试验](ui_optimization_report.md)

后续研发保持默认堆和独立设置进程。Segment 首轮启动内存偏高，长会话和运行时堆验证仍缺。空白框架稳定私有提交 71.28 MiB，完整首屏为 82.31 MiB。项目的 70 MiB／30 MiB 建议值尚未达到，框架样本仍有窗口几何和首帧采样限制。 [框架基线](ui_performance_baseline.md) · [堆对照](ui_heap_comparison.md)

现有回归为 **46/48**。仅重跑失败项仍失败。长截图虚拟光标测试无法完成滚轮注入和首次拼接，录屏固定区域样本没有识别到预期的绿色和红色像素，跟随窗口子场景通过。随后核对时前台为 LockApp。需要在已解锁的可见桌面复测才能区分环境与产品行为。原始日志为 `build/ui-architecture/phase9-existing-regression.log` 和 `phase9-regression-retry.log`。开着 Settings 同时执行真实捕获和插件功能的回归仍待补。

后续确认桌面已解锁后，这两个测试均通过，耗时分别为 2.50 秒和 6.18 秒。保留完整运行的 46/48，以及解锁后单次复测的 2/2。原始日志为 `build/ui-architecture/phase9-regression-unlocked.log`。

并行对照结束后，在解锁桌面重新运行了完整套件，**48/48 通过**，总耗时 74.62 秒。记录为 `build/ui-architecture/phase9-full-unlocked.log`。

同一解锁桌面做了六项真实用例的无设置／设置并行对照，两轮均为 6/6，合计耗时为 27.72／27.33 秒。覆盖 WGC 监控帧、OCR 工作流、长截图虚拟光标和拼接、固定区域和跟随窗口录屏、离线翻译以及 OCR 到翻译的集成。各功能由真实测试进程执行，同时让隔离 Core 的 WinUI Settings 停留在常规页。设置 PID 的样本覆盖完整 CTest 区间。该测量不覆盖生产 Core 内由工具栏发起的同实例并发，也不将单轮耗时差当作性能收益。原始对照日志为 `phase9-desktop-baseline.log`、`phase9-concurrent-settings/ctest.log`，并行起止时间和设置进程采样均在后一个目录。

拆分负载后，12 分钟静置／导航／周期保存的晚段私有提交分别变化 −0.16／+0.93／+1.19 MiB。导航和保存都值得继续归因，单轮证据还不能选定主要分配来源。 [负载拆分报告](ui_optimization_report.md)

CPU/GPU 点采样已完成。WPR 记录受当前 Windows 性能分析策略阻拦，仍缺首帧、调度唤醒和合成轨迹。阶段 4 正式采用门槛仍待验收，干净系统按此前约定暂缓。 [CPU/GPU 报告](ui_rendering_performance.md)
