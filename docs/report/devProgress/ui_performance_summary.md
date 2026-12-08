# UI 性能阶段结论

## 0.5.3-RC save-retry 写盘复验

2026-12-05（UTC+8），在断网的 `nskry-win11-053` 上安装 `NskrySetup-0.5.3-RC-save-retry.exe`。来宾为 Windows 11 x64 Build 26300.9457、4 vCPU、4608 MiB。安装器 SHA-256 为 `2d9c4c436b516042dc3946dfa9f25486550599b6305065e74319a6fd583a7618`。共享盘上的五个交付文件均与本地清单一致，两轮日志里的 Core、Settings 和测量脚本哈希也与该候选一致。 [交付校验清单](../../../build/release-0.5.3-save-retry/vm-handoff/SHA256SUMS.txt)

| 验收项 | 结果 | 实测依据 |
|---|---|---|
| 连续热键保存 | **PASS** | 60/60 次请求值与落盘值一致，WinUI 正常退出。 [逐次核对](../../../build/release-0.5.3-save-retry/vm-retest/mixed-smoke-053-save-retry-20261205-052108/hotkey-saves.csv) |
| 两小时 Mixed | **PASS** | Core 和 Settings 均有 1440/1440 个采样点，七类动作各完成 60 次，60/60 次热键保存成功，WinUI 正常退出。旧候选的写盘回滚未再出现。 [会话汇总](../../../build/release-0.5.3-save-retry/vm-retest/mixed-053-save-retry-20261205-052621/session-summary.json) |
| 会话资源 | 峰值低于初始内存预算 | 等负载窗口中，Core 私有提交中位数从 3.18 升至 3.26 MiB，句柄 193 → 193。Settings 私有提交从 60.85 升至 72.38 MiB，峰值 72.80 MiB，句柄 789 → 794。会话内增长归因延后。 |
| Release 回归 | **PASS** | 本地最终候选完整 CTest 48/48 通过。 [CTest 日志](../../../build/release-0.5.3-save-retry/local-ctest.log) |

共享盘原始目录为 `S:\Nskry\stage4\results\mixed-smoke-053-save-retry-20261205-052108` 和 `S:\Nskry\stage4\results\mixed-053-save-retry-20261205-052621`。本地逐文件归档并校验 SHA-256，依据原始 CSV 重新计算的会话汇总与导出 JSON 一致。之前的干净部署通过记录对应原版 0.5.3-RC，本次修复包在既有 VM 上安装验证。 [原版部署报告](../../../build/release-0.5.3-accept/vm-deployment/验收结论.md)

**阶段 4 为 CONDITIONAL，Win32 为正式设置前端，WinUI 按需启用。** 写盘项已关闭。原版 0.5.3-RC 的 30 次 WinUI 冷启动中，窗口出现 P95 为 3811.45 ms，已超过首次可交互的 1500 ms 预算。热启动窗口出现 P95 为 245.65 ms，正式交互就绪尚缺同批数据。实体机 GPU 帧时间、光学首帧、输入延迟和游戏并发按此前安排延后。 [阶段 4 门槛](../../Nskry_UI_Architecture_and_Performance_Spec.md#101-winui-3-正式采用决策) · [原版冷／热启动对照](../../../build/release-0.5.3-accept/vm-performance/open-comparison.json)

## 0.5.1 Release 功能验收

本轮接受现有性能，复用两批 100 轮回收记录和已完成的混合长测。阶段 4 的正式采用评估保留，预览随候选包按需启用。

- 常规页通知、外观页窗口阴影与主题、快捷键页全局热键均实际修改并保存，重启 Core 和 Settings 后保留。系统占用的热键被拒绝，配置文件哈希未变。插件页加载 Long Screenshot，管理入口在 Win32 插件管理页选中同一插件。
- 热键录制中分别强制终止 WinUI 进程和关闭仍存活的测试子进程的 IPC。两次均由原 Core 响应全局热键、保存 160×120 PNG 并通过托盘打开新 WinUI 实例。
- 深浅色在正常桌面实测。100%／125%／150% 缩放下窗口位于工作区，四页可打开，键盘能切页，「应用」可见。解锁桌面运行 Release CTest，48/48 通过，耗时 74.50 秒。
- 用 Inno 安装包在独立目录从 0.5.0 升级到 0.5.1。候选包保留旧版生成且已编辑的配置，WinUI 加载该配置。普通启动走 Win32，移开预览程序后自动回退至 Win32，并加载同一份配置。验收使用 Core-only 安装类型，随后卸载测试安装。最终包排除了链接调试产物，并复核已安装的 Core 和 236 个 Settings 文件与测试构建的哈希一致。

原始记录位于 `build/ui-architecture`，包括 `phase10-functional-console.log`、`phase10-ipc-console.log`、`phase10-dpi-console.log`、`phase10-ctest-desktop.log`、`phase10-package-console.log` 和 `phase10-final-payload.log`。此轮将两小时内存归因、空闲能耗优化、光学首帧和干净环境部署列为延后项。

## 已有性能证据

默认堆设置已完成 100 次独立进程开关和 30／60 分钟长会话。100 次开关全部正常退出。Core 稳定保留 196 个句柄，首次开窗前为 182 个。第二批 100/100 正常退出，私有提交未重现预设增长信号，预热后的 80 轮均处在预热区间。严格冷态恢复仍未达标，私有提交无分配栈归因。 [Core 资源归因](core_resource_attribution.md)

默认堆 Settings 的 30／60 分钟混合会话按等工作负载窗口比较，晚段私有提交分别增加 3.00 MiB 和 14.13 MiB。另一次 30 分钟复测增加 8.77 MiB。三轮均正常退出。导航外层控件复用实验降低了单轮切页 P95，但未降低提交增长，候选未合入。 [导航与长会话](ui_navigation_stress.md) · [优化试验](ui_optimization_report.md)

后续研发保持默认堆和独立设置进程。同一构建只改嵌入 manifest 的 60 次启动全部正常退出，Segment 两批的就绪私有提交中位数均略高于默认组。两对 30 分钟会话交换顺序后，Segment 晚段私有提交仍比默认堆低约 16–17 MiB。已经用调试器确认两个进程的默认堆类型。空白框架稳定私有提交 71.28 MiB，完整首屏为 82.31 MiB。项目的 70 MiB／30 MiB 建议值尚未达到，框架样本仍有窗口几何和首帧采样限制。 [框架基线](ui_performance_baseline.md) · [堆对照](ui_heap_comparison.md)

最初回归为 **46/48**。仅重跑失败项仍失败。长截图虚拟光标测试无法完成滚轮注入和首次拼接，录屏固定区域样本没有识别到预期的绿色和红色像素，跟随窗口子场景通过。随后核对时前台为 LockApp。原始日志为 `build/ui-architecture/phase9-existing-regression.log` 和 `phase9-regression-retry.log`。

后续确认桌面已解锁后，这两个测试均通过，耗时分别为 2.50 秒和 6.18 秒。保留完整运行的 46/48，以及解锁后单次复测的 2/2。原始日志为 `build/ui-architecture/phase9-regression-unlocked.log`。

并行对照结束后，在解锁桌面重新运行了完整套件，**48/48 通过**，总耗时 74.62 秒。记录为 `build/ui-architecture/phase9-full-unlocked.log`。

同一解锁桌面做了六项真实用例的无设置／设置并行对照，两轮均为 6/6，合计耗时为 27.72／27.33 秒。覆盖 WGC 监控帧、OCR 工作流、长截图虚拟光标和拼接、固定区域和跟随窗口录屏、离线翻译以及 OCR 到翻译的集成。各功能由独立测试进程执行。设置 PID 的样本覆盖完整 CTest 区间。原始对照日志为 `phase9-desktop-baseline.log`、`phase9-concurrent-settings/ctest.log`。

生产 Core `2e98e1c` 另完成无设置／设置打开的截图与本地 OCR 对照。两组从真实全局热键进入框选，保存的 160×120 PNG 中心像素均为 `FF14B446`。本地 Provider 在两组均识别出 `TEST 42`。设置打开组的 Core PID 4828 在保存和识别后仍有同一个 Settings PID 6536。首次截图自动化卡在系统文件名控件，另一次试跑未等测试颜色显示；首次 OCR 试跑的隔离 Provider 未启用。修正测试预置后通过。复测原始数据在 `build/ui-architecture/phase9-production-core-ocr-verified-2e98e1c`。生产 Core 内的其余三项对照结果见下文。 [复现命令](ui_performance_execution.md)

拆分负载后，12 分钟静置／导航／周期保存的晚段私有提交分别变化 −0.16／+0.93／+1.19 MiB。周期保存复测为 +2.16 MiB，快照将后段变化缩小到已有私有地址区间的提交。当前缺少堆分配栈和对象保留关系，无法确认具体来源或泄漏。 [负载拆分报告](ui_optimization_report.md)

CPU/GPU 点采样已完成。经临时管理员授权，轻量 WPR 轮取得零丢失的调度与合成记录。DWM 首次归属 Settings 渲染为开窗请求后 181.19 ms。12 对桌面采样区分了窗口就绪和画面稳定。物理显示首帧、长时空闲唤醒和能耗仍缺充分证据。 [CPU/GPU 报告](ui_rendering_performance.md)

## 验收状态

| 检查项 | 状态 | 实测依据 |
|---|---|---|
| WinUI 设置进程和归属子进程回收 | 通过 | Win32／WinUI 对照中 WinUI 30/30 正常退出，后续 100/100 正常退出，关闭后 1／5／30 秒均未发现残留子进程。 [回收专项](settings_resource_recovery.md) · [100 轮记录](core_resource_attribution.md) |
| Core 严格恢复与多轮增长 | 通过正式关闭回收门槛，严格冷态仍有固定差额 | 接收缓冲区修复版 100/100 正常退出。Core 关窗后私有提交未检出累积趋势，第 100 轮关闭后 30 秒较冷态中位数高 176 KiB。两个 Windows AppCompat 句柄在首轮生成，Core 退出时释放。 [Core 归因](core_resource_attribution.md) |
| Settings 稳定内存与长期导航 | 两小时会话完成，增长归因未完成 | 1,440 个采样点和 60 次写回，Settings 正常退出。等负载窗口的私有提交增加 8.38 MiB，峰值 114.26 MiB，句柄与线程中位数稳定。首屏 70 MiB／30 MiB 建议值仍未达到。 [框架基线](ui_performance_baseline.md) · [导航与长会话](ui_navigation_stress.md) |
| 空闲性能与渲染 | 本机已取得长时空闲能耗与桌面帧证据，面板光学时间待验证 | 五轮带 QPC 时戳的桌面采样显示首个非均一客户区中位数 152.51 ms。同轮 ETL 重放仍无唯一 DWM Present 匹配。四轮最小化约 127–128 次唤醒/秒，三轮 Settings E3 CPU 估算为每秒 8.49–8.86，包含 10 分钟对照。整机 CPU package 差值跨轮变化。 [CPU/GPU 报告](ui_rendering_performance.md) |
| 启动、交互与功能 | 已跑功能通过，多轮延迟对照待测 | 解锁后的完整回归 48/48，独立功能进程与 Settings 并行测试 6/6，生产 Core 同实例截图保存、本地 OCR、离线翻译、竖向拼接和定区录屏对照各 2/2。维持现有页面生命周期及默认堆。 [试验结果](ui_optimization_report.md) |

命名管道 DACL 改动后重新构建 Release Core 和输入设置测试。交互桌面完整回归 **48/48**，耗时 91.61 秒。日志位于 `build/ui-architecture/binary-acl-full-regression.log`。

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

翻译本轮未取得有效配对。实际截图识别出 TEST 42，但离线工作进程返回语言包加载失败。注册路径下的必需文件和简体语言标记都存在，之前的独立探针传入了明文，工作进程要求本机加密输入。该探针退出码不能用来判断语言包。随后用正确的加密输入和仓库准备的语言包重跑，正式工作进程成功输出「试 试 42」。诊断时可用物理内存约 313–643 MiB，现有证据无法确认分配失败是原因。失败记录保存在 `build/ui-architecture/phase9-latency-translate-probe-4`，不影响此前的单轮功能通过结论。 [复现方法](ui_performance_execution.md)

翻译复测在生产 Core 上取得 8 个完整配对，第 9 轮无设置成功、设置打开时再度返回语言包加载失败。第 10–12 轮未执行。8 个成功配对中，无设置与设置打开的结果延迟中位数／P95／最大值分别为 1912／2116／2151 ms 与 2262／2561／2571 ms，同轮差值中位数 +343 ms。这个差异只描述成功的 8 对，翻译延迟专项仍未通过完整验收，也没有证据将失败归因于 Settings。原始数据、失败记录和完整配对的单独统计见 `build/ui-architecture/phase9-latency-translate-7`。

进一步诊断中，正式工作进程使用加密测试输入直接运行 **24/24 成功**，启动前系统可用提交量为 731–1027 MiB。注册包与仓库准备的 en-zh 模型、配置、词表及分词文件 SHA-256 完全一致。生产界面另一次复测在无设置组也复现过模型加载失败（`phase9-latency-translate-8/failures.csv`）。随后在每次翻译前采样，首对无设置组以 755.88 MiB 可用提交量成功，设置打开组以 540.00 MiB 失败（物理内存分别为 472.04、322.41 MiB）。这些数字是启动翻译前的快照。与已知约 650 MiB 的冷加载私有峰值相符，但仍缺失败分配的直接证据。当前保留工作进程内存上限与正式堆配置。原始数据见 `build/ui-architecture/phase9-worker-repeated/runs.jsonl` 及 `build/ui-architecture/phase9-latency-translate-9`。

### 翻译完整复测

原版正式工作进程完成 12/12 组交替对照，24 次均产出预期译文。无设置与设置打开的延迟中位数／P95／最大值分别为 1847／2154／2309 ms 与 1793／2414／2514 ms，同轮差值中位数为 −91.50 ms。前一批 8 个成功配对的 +343 ms 未在完整复测中重现，成功批次的尾部仍有波动。

发起翻译前，无设置组系统可用提交量为 587–3090 MiB，设置打开组为 723–2999 MiB。与先前 540 MiB 的失败快照一起看，提交余量仍是值得验证的因素，但快照无法还原加载过程中的最低余量或失败分配。已构建单独的诊断工作进程供后续低余量复现，正式程序与内存上限保持原配置。原始计时、逐轮内存和功能结果见 `build/ui-architecture/phase9-latency-translate-10`。完整配对已采齐，历史间歇加载失败仍待归因。

### 离线引擎加载失败的受控复现

对同一份 en-zh 语言包和固定加密输入，只限制诊断工作进程的私有提交量。按 1024／540／650／600／540／1024 MiB 顺序运行。540 MiB 两次和 600 MiB 一次均返回原先界面显示的 `pack_load`，诊断进程记录的原始异常均为 `RuntimeError: mkl_malloc: failed to allocate memory`。650 MiB 与两个 1024 MiB 对照均成功，私有提交峰值约 647–653 MiB。限制作用于单个诊断进程，历史失败时的系统提交量是整机快照，数值不能直接互换。

修改正式 worker 对已确认的 MKL 分配异常及 Python MemoryError 使用已有 `memory` 错误代码。正常结果、其他模型加载错误和 1024 MiB 的正式上限沿用原协议及行为。策略测试 10/10；重新冻结工作进程后按同一顺序复测，三个受限失败均返回 `memory`，其余三个成功。测试夹具、原始异常、前后 JSONL 位于 `build/ui-architecture/phase9-diagnostic-worker`。受控结果验证内存不足能产生之前的错误，历史运行仍缺当次分配记录。

### 单线程降峰对照

开发解释器在两种翻译方向各跑六组交替对照，24 个新进程均完成。同一方向的固定文本译文哈希一致。由两线程改为单线程时，英→中峰值中位数从 649.08 降至 634.43 MiB，中→英从 648.00 降至 633.29 MiB。依赖导入后进程已提交约 513 MiB，构造模型后峰值约 621–622 MiB，单线程主要减少首次推理时的峰值。实验开始时整机可用提交为 5352–5388 MiB。原始数据位于 `build/ui-architecture/phase9-runtime-threads-ab.json`。

冻结候选复用加密输入及独立 Job 限制。1024 MiB 对照峰值为 653.01／638.22 MiB（两线程／单线程）。645 MiB 下两线程 1/2 成功，单线程 2/2 成功。640 MiB 两组均 2/2。630 MiB 各只跑一次，两线程成功，单线程返回 `engine`。600 和 540 MiB 两组均返回 `memory`。这组结果支持约 15 MiB 的健康条件降峰，对低余量成功率的作用仍不稳定。本轮沿用生产线程数与内存上限。原始结果位于 `build/ui-architecture/phase9-worker-threads-ab/results.jsonl`。

### OpenBLAS 导入阶段降峰

分段采样将导入时的主要提交增量定位到 CTranslate2 间接导入 NumPy。基线导入 NumPy 后的进程峰值约 508 MiB，限制 OpenBLAS 为一线程后约 25 MiB。提前构造模型约能减少构造阶段 12 MiB，完整进程峰值基本相同。只跳过 cuDNN 的显式预加载也基本无差异，当前 CTranslate2 DLL 对 cuDNN 有直接依赖。关掉 MKL 内部内存池或换后端的收益主要出现在推理阶段，未降低模型构造峰值。分段数据见 `phase9-runtime-loading-ab-verified.json` 与 `phase9-runtime-numpy-loading.json`。

正式 worker 入口在导入运行库前将 `OPENBLAS_NUM_THREADS` 设为 1，仍使用两条 CTranslate2 内部推理线程。按两个方向各两次、交替运行原版和新冻结版，Job 上限 250／400／600 MiB 时，新版分别 4/4 成功，原版均 0/4。1024 MiB 下两版均 4/4，译文一致。原版成功峰值为 651.58–653.27 MiB，新版所有轮次为 168.79–170.90 MiB。新冻结版测试显式继承了 `OPENBLAS_NUM_THREADS=16`，验证 worker 能在自有进程内覆盖该值。复测验证了进程级限额，实际整机低提交余量仍未测。原始数据在 `build/ui-architecture/phase9-worker-production-cap/results.jsonl`。同一新冻结版通过现有离线翻译插件和 OCR → 翻译集成测试。

随后在本机实际压低系统提交余量，以每方向一次正常对照和四次低余量启动运行相同冻结 worker、模型与加密输入。未使用进程 Job 内存限额。低余量组启动前可用提交为 665.03–665.75 MiB，运行中观测最低 480.86 MiB，整机提交上限没有扩张。8/8 正常退出，各方向译文均与对照一致。轮间释放夹具提交的私有页，并记录进程每约 15 ms 的系统计数。该结果覆盖独立 worker 的冷启动与短句推理。原始数据位于 `build/ui-architecture/phase9-system-commit-low/results.jsonl`。
