# UI 性能阶段结论

默认堆设置已完成 100 次独立进程开关和 30／60 分钟长会话。100 次开关全部正常退出。Core 稳定保留 196 个句柄，首次开窗前为 182 个。100 轮私有提交轻微上移，尚无第二个相同规模批次或分配栈归因。 [Core 资源归因](core_resource_attribution.md)

默认堆 Settings 的 30／60 分钟混合会话按等工作负载窗口比较，晚段私有提交分别增加 3.00 MiB 和 14.13 MiB。另一次 30 分钟复测增加 8.77 MiB。三轮均正常退出。导航外层控件复用实验降低了单轮切页 P95，但未降低提交增长，候选未合入。 [导航与长会话](ui_navigation_stress.md) · [优化试验](ui_optimization_report.md)

后续研发保持默认堆和独立设置进程。同一构建只改嵌入 manifest 的 60 次启动全部正常退出，Segment 两批的就绪私有提交中位数均略高于默认组。两对 30 分钟会话交换顺序后，Segment 晚段私有提交仍比默认堆低约 16–17 MiB。已经用调试器确认两个进程的默认堆类型。空白框架稳定私有提交 71.28 MiB，完整首屏为 82.31 MiB。项目的 70 MiB／30 MiB 建议值尚未达到，框架样本仍有窗口几何和首帧采样限制。 [框架基线](ui_performance_baseline.md) · [堆对照](ui_heap_comparison.md)

最初回归为 **46/48**。仅重跑失败项仍失败。长截图虚拟光标测试无法完成滚轮注入和首次拼接，录屏固定区域样本没有识别到预期的绿色和红色像素，跟随窗口子场景通过。随后核对时前台为 LockApp。原始日志为 `build/ui-architecture/phase9-existing-regression.log` 和 `phase9-regression-retry.log`。

后续确认桌面已解锁后，这两个测试均通过，耗时分别为 2.50 秒和 6.18 秒。保留完整运行的 46/48，以及解锁后单次复测的 2/2。原始日志为 `build/ui-architecture/phase9-regression-unlocked.log`。

并行对照结束后，在解锁桌面重新运行了完整套件，**48/48 通过**，总耗时 74.62 秒。记录为 `build/ui-architecture/phase9-full-unlocked.log`。

同一解锁桌面做了六项真实用例的无设置／设置并行对照，两轮均为 6/6，合计耗时为 27.72／27.33 秒。覆盖 WGC 监控帧、OCR 工作流、长截图虚拟光标和拼接、固定区域和跟随窗口录屏、离线翻译以及 OCR 到翻译的集成。各功能由独立测试进程执行。设置 PID 的样本覆盖完整 CTest 区间。原始对照日志为 `phase9-desktop-baseline.log`、`phase9-concurrent-settings/ctest.log`。

生产 Core `2e98e1c` 另完成无设置／设置打开的截图与本地 OCR 对照。两组从真实全局热键进入框选，保存的 160×120 PNG 中心像素均为 `FF14B446`。本地 Provider 在两组均识别出 `TEST 42`。设置打开组的 Core PID 4828 在保存和识别后仍有同一个 Settings PID 6536。首次截图自动化卡在系统文件名控件，另一次试跑未等测试颜色显示；首次 OCR 试跑的隔离 Provider 未启用。修正测试预置后通过。复测原始数据在 `build/ui-architecture/phase9-production-core-ocr-verified-2e98e1c`。生产 Core 内的其余三项对照结果见下文。 [复现命令](ui_performance_execution.md)

拆分负载后，12 分钟静置／导航／周期保存的晚段私有提交分别变化 −0.16／+0.93／+1.19 MiB。周期保存复测为 +2.16 MiB，快照将后段变化缩小到已有私有地址区间的提交。当前缺少堆分配栈和对象保留关系，无法确认具体来源或泄漏。 [负载拆分报告](ui_optimization_report.md)

CPU/GPU 点采样已完成。WPR 记录受当前 Windows 性能分析策略阻拦，仍缺首帧、调度唤醒和合成轨迹。阶段 4 正式采用门槛仍待验收，干净系统按此前约定暂缓。 [CPU/GPU 报告](ui_rendering_performance.md)

## 验收状态

| 检查项 | 状态 | 实测依据 |
|---|---|---|
| WinUI 设置进程和归属子进程回收 | 通过 | Win32／WinUI 对照中 WinUI 30/30 正常退出，后续 100/100 正常退出，关闭后 1／5／30 秒均未发现残留子进程。 [回收专项](settings_resource_recovery.md) · [100 轮记录](core_resource_attribution.md) |
| Core 严格恢复与多轮增长 | 严格恢复未通过，持续增长证据不足 | 关闭后常驻句柄从 182 变为 196，后续 80 轮保持 196。100 轮中预热后私有提交出现轻微上移，未完成分配归因。 [Core 归因](core_resource_attribution.md) |
| Settings 稳定内存与长期导航 | 建议预算未达到，增长归因未完成 | Ready 后 2 秒完整首屏中位为 82.31／32.59 MiB；有限轮次无法判定是否存在持续增长。 [框架基线](ui_performance_baseline.md) · [导航与长会话](ui_navigation_stress.md) |
| 空闲性能与渲染 | 点采样完成，首帧、唤醒和能耗证据不足 | 默认堆 30 分钟的三种空闲态 CPU 中位数均为 0%；5 秒点采样无法覆盖短促峰值。 [CPU/GPU 报告](ui_rendering_performance.md) |
| 启动、交互与功能 | 已跑功能通过，多轮延迟对照待测 | 解锁后的完整回归 48/48，独立功能进程与 Settings 并行测试 6/6，生产 Core 同实例截图保存、本地 OCR、离线翻译、竖向拼接和定区录屏对照各 2/2。维持现有页面生命周期及默认堆。 [试验结果](ui_optimization_report.md) |

## 生产 Core 同实例插件并发补测

沿用原版 Core 二进制和默认堆设置进程。每个插件场景分别运行无设置和设置打开两组，使用独立应用配置并从真实全局热键进入框选。打开组操作完成后仍由同一个 Core 持有原来的 Settings 子进程。以下是功能对照，每组各一轮。

| 工作流 | 无设置 | 设置打开 |
|---|---|---|
| 本地截图翻译 | OCR 得到 TEST 42，离线输出「试 试 42」 | 原文与译文相同 |
| 竖向长截图 | 160×120 视口移动 32 px 后拼成 160×152 | 同尺寸拼接成功 |
| 定区 MP4 | H.264，160×120，41 帧，1.359 秒 | H.264，160×120，40 帧，1.320 秒 |

录屏经过完整解码。长截图使用确定性的移动视口验证首拼，滚轮转发由已有单独回归覆盖。翻译验证离线链路与前后一致性。原始记录在 `build/ui-architecture/phase9-prod-{translate,scroll,record}-6`，录屏目录含两份 MP4 与 ffprobe JSON。 [复现方法](ui_performance_execution.md)

## 多轮交互延迟

相同 Core 与 Settings 构建，按插件组合分别运行 12 组交替对照。每格为中位数／P95／最大值，单位 ms。最后一列是每对的「设置打开减无设置」中位数。窗口和结果每 50 ms 轮询，较小差值低于观测分辨率。

| 操作 | 无设置 | 设置打开 | 同轮差值中位数 |
|---|---:|---:|---:|
| 长截图首拼 | 72／111／124 | 77／123／123 | −0.14 |
| 录屏停止到结果就绪 | 320／336／347 | 325／330／332 | +5.92 |
| OCR 出结果 | 1073／1167／1206 | 1070／1322／1457 | −2.57 |

三个批次均完成 12/12 对。OCR 尾部样本较慢，当前样本不足以判定尾延迟变化。每个批次也保留了截图框选、保存对话框、PNG 写入和插件框选的原始计时。目录分别为 `build/ui-architecture/phase9-latency-scroll-5`、`phase9-latency-record-5` 和 `phase9-latency-ocr-6`。

翻译本轮未取得有效配对。实际截图识别出 TEST 42，但离线工作进程返回语言包加载失败。注册路径下的必需文件和简体语言标记都存在，单独运行工作进程时，注册包和仓库准备的包均以 1 退出。诊断时可用物理内存约 313–643 MiB，现有证据无法确认分配失败是原因。失败记录保存在 `build/ui-architecture/phase9-latency-translate-probe-4`，不影响此前的单轮功能通过结论。 [复现方法](ui_performance_execution.md)
