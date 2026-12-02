# Core 资源残留归因

基线应用源码 `2e98e1c`，使用同一个默认堆测试构建和隔离插件目录。完整 100 轮原始输出保存在 `build/ui-architecture/phase4-core-100-2e98e1c`。每轮保留 1／5／30 秒的时间点、Core 与设置 PID、内存、线程、累计 CPU 时间、句柄、GDI 和 USER。 [复现方法](ui_performance_execution.md)

保留上一阶段冷态最小值至最大值的严格恢复判定。预热基线取第 11–20 轮开窗前 Core 样本，比较第 21–100 轮关闭 30 秒后的区间命中数、最后 10 轮中位数相对预热中位数的差值，并结合整个序列判断趋势。

## 第 10 轮检查点

第 1–10 轮均正常退出。第 10 轮关闭后 30 秒，Core 私有提交为 2.63 MiB，私有工作集为 2.00 MiB，有 196 个句柄及两个线程。与上一阶段同构建的冷态快照 182 个句柄相比，类型差值为 Event +2、IRTimer +2、IoCompletion +1、Key +1、Thread +1、TpWorkerFactory +1、WaitCompletionPacket +2，另有四个无法读取类型的对象。比较的是同构建的两个进程快照，不能据此逐一匹配句柄身份。

同一轮关闭后没有 Settings PID。快照未出现新增 Job 或 Process 类型。结合上一阶段开闭前后的同进程快照，当前证据支持设置专属 Job 和子进程句柄随会话释放。保留的计数中有线程池及等待设施，尚无分配栈确认私有提交的来源。

原始句柄快照为 `core-handles-post30-round-10.csv`，触发时间与 PID 见同目录的 `core-handle-checkpoints.csv`。该快照是旁路诊断，不作为时间或 CPU 统计样本。第 10 轮检查点不能代替 100 轮结论。

## 100 轮结果

同一个 Core 连续执行 100 轮。Settings 100 次正常退出，关闭耗时中位数／P95／最大值为 140.83／236.29／300.93 ms。关闭后 1、5、30 秒均未观察到 Settings 或其他残留子进程。第 100 轮的计数已保存，旁路 PSS 快照未捕获到该时点。

| 关闭 30 秒后的指标 | 落入冷态区间 | 第 21–100 轮落入预热区间 | 最后 10 轮中位数相对预热 |
|---|---:|---:|---:|
| 私有提交 | 19/100 | 71/80 | +0.27 MiB |
| 私有工作集 | 0/100 | 4/80 | −0.72 MiB |
| 进程句柄 | 0/100 | 80/80 | 0 |
| GDI / USER | 100/100 | 80/80 | 0 |

第 21–100 轮句柄、GDI、USER 分别保持 196、10、7。严格冷态恢复仍未达标。本批私有提交触发了预设的轻微增长信号，预热后早晚窗口差为 +0.43 MiB，末轮 3.63 MiB，低于 4 MiB 预热预算。上一阶段两个短批次没有复现该信号，当前无法确认持续增长或分配来源。工作集晚段下降，单凭工作集变化无法判断分配是否释放。

原始资料为同目录的 `samples.csv`、`rounds.csv`、`actions.csv`、`metadata.json` 和 `summary.json`。

## 第二批 100 轮

同构建与同负载再跑 100 轮，100/100 正常退出。关闭耗时中位数／P95／最大值为 145.21／171.37／210.93 ms；关闭后 1／5／30 秒均无归属子进程。

| 关闭后 30 秒 | 冷态区间命中 | 第 21–100 轮预热区间命中 |
|---|---:|---:|
| Core 私有提交 | 7/100 | 80/80 |
| Core 私有工作集 | 0/100 | 62/80 |
| Core 进程句柄 | 0/100 | 80/80 |
| Core GDI / USER | 100/100 | 80/80 |

与上批相比，私有提交的预设增长信号没有重现。预热早晚中位数差 +0.54 MiB，但成对斜率中位数为 0，且后 80 轮全部处于预热区间。总工作集仍出现小幅上移信号。严格恢复仍未通过。Core 同一进程的快照从开窗前 182 个句柄变为第 1 轮后 198 个，第 10 和 100 轮后均为 196 个。第 10 到第 100 轮与初始状态的类型差完全一致，包括一个线程池工厂、一个 I/O 完成端口及两个等待完成包，四个句柄类型不可读。现有证据支持首次使用后的常驻开销，无法仅凭对象类型精确归属私有提交。

第 85 轮发生父进程 PID 复用。四个系统进程均比该轮 Settings 早一天以上创建，故保存原始 CSV，并仅从派生汇总排除 80 条误归属记录。原始 CSV 和 PSS 快照位于 `build/ui-architecture/phase4-core-100-repeat-2e98e1c`，派生统计和创建时间证据位于 `build/ui-architecture/phase4-core-100-repeat-verified-2e98e1c`。采样器已加入创建时间校验和对持续存在但无法读取的旧进程的排除逻辑。修正后的实跑一轮正常退出，路径为 `build/ui-architecture/phase4-collector-fixed-smoke`。

## 关窗后的线程栈

独立旁路轮在同一个隔离 Core 上开窗前、Settings 正常退出后 30 秒分别执行 CDB 非侵入式附加（`-pv`、`~* k` 和 `!tp pool 0 1`）。开窗前识别到 2 个 Windows 线程池，关窗后为 3 个。原有 3 个池工作线程仍在，新增 2 个，均停在 `ntdll!TppWorkerThread → NtWaitForWorkViaWorkerFactory`，3 个池的队列长度均为 0。GDI+ 后台线程在开窗前已存在。句柄表从 182 到 198，与 100 轮首轮相符。证据确认一部分残留属于空闲线程池，未识别到设置 IPC 工作线程残留，额外线程池最初由谁创建、私有提交的完整分配来源仍未知。保留现有生命周期，避免强行清理 Windows 管理的池。原始证据见 `build/ui-architecture/phase4-core-pool-stacks`。 [线程池诊断命令](https://learn.microsoft.com/en-us/windows-hardware/drivers/debuggercmds/-tp)

## 首次创建栈与管道改动

同一原版 Core 上用 CDB 观察 `ntdll!TpAllocPool` 和 `ntdll!NtCreateWorkerFactory`。首次请求前的 10 秒窗口内维持 182 个句柄，两处断点均未命中。首开请求后，两个断点命中于同一条调用链。Core 创建私有命名管道时调用 `ConvertStringSecurityDescriptorToSecurityDescriptorW`，经 `sechost!LsaLookupClose` 与 RPCRT4 到 `CreateThreadpool`。这条栈在 Settings 窗口就绪前捕获。诊断轮用于识别创建路径，附加调试器后的时间与计数不纳入回收验收。原始记录为 `build/ui-architecture/phase4-core-factory-first-open-nav/debug.log`。

改用令牌中的二进制登录 SID 构造受保护的 DACL，保留该 SID 的 `GENERIC_ALL` 访问、单一管道实例以及拒绝远程客户端的配置。独立设置进程仍沿原 IPC 握手启动。 [低层 ACL 接口](https://learn.microsoft.com/en-us/windows/win32/secauthz/low-level-acl-and-ace-functions) · [命名管道访问控制](https://learn.microsoft.com/en-us/windows/win32/ipc/named-pipe-security-and-access-rights)

以原版 Release 夹具重新链接改过的一个对象文件，沿用相同的 Settings 二进制和惰性插件目录。输入设置与 IPC 隔离测试通过。候选夹具五次开窗、切四页并正常关闭，关闭后 30 秒均无 Settings 或归属子进程。Core 本轮初始 188 个句柄，五轮各回到 190。私有提交从首开前的 2.67 MiB 变为各轮 2.55–3.19 MiB。原版两批的基线是其他进程，句柄和提交判定均使用各自的冷态样本。剩余两个句柄和提交变化仍需归因，严格恢复尚未达到。原始样本在 `build/ui-architecture/phase4-binary-acl-rounds`。

随后对候选单独重复 CDB 断点轮。首开到关闭后 30 秒均未命中两个创建断点。旁路句柄快照从 182 到 184，只新增一个当前用户的 `Software\Microsoft\Windows NT\CurrentVersion` 注册表键和一个类型不可读的句柄。首开前与关闭后均有 5 个线程，Core 私有提交减少 20 KiB，地址空间快照中已提交的 `MEM_PRIVATE` 合计减少 24 KiB。这一轮采用单次常规页开关，四页切换轮里的周期性提交变化仍缺分配栈。原始快照在 `build/ui-architecture/phase4-binary-acl-breakpoints`。

用 `!htrace -diff` 复测，关闭后仍只有两个新增句柄。CDB 确认它们都由 Core 的同一线程打开，其中一个是上述注册表键，另一个无法复制（错误 50）。该工具在本机没有返回两条记录的栈帧。随后在另一轮直接拦截 `NtOpenKey`，捕获了 `CreateProcessW → BasepQueryAppCompat → CompatCachepUserPermLayerExists → NtOpenKey` 对同一路径的访问。此轮关闭后也为 184 个句柄，私有提交较开窗前低 4 KiB。由此将已命名句柄定位到 Windows 创建子进程时的应用兼容性检查。另一个句柄和四页切换后的提交波动仍待归因。原始记录位于 `phase4-binary-acl-htrace` 与 `phase4-binary-acl-registry-stack`。 [CDB 句柄跟踪命令](https://learn.microsoft.com/en-us/windows-hardware/drivers/debuggercmds/-htrace)

## 两个残留句柄的内核归因

管理员短追踪启用 `OB_HANDLE`、`VIRT_ALLOC` 及创建栈，47.60 秒内事件和缓冲区零丢失。按同一轮 Core PID、PSS 句柄值和 ETW 对象地址匹配创建及关闭事件。关窗后 30 秒的 `0x2d4` 为 `EtwRegistration`，创建栈为 `BasepQueryAppCompat → PerfScenarioStart → EtwEventRegister → NtTraceControl`。另一个 `0x2d8` 为 `CompatCachepUserPermLayerExists` 打开的同一注册表键。两者都在 Core 进程退出时关闭。这个结果确认了两个对象的归属。按冷态句柄逐项相等的判定仍有固定差额，正式架构规格另以 100 轮无累积趋势及稳定 Private Bytes 增幅判定。原始路径为 `build/ui-architecture/phase4-binary-acl-handle-etw`。

## 管道 DACL 修复后的 100 轮

同一个 Core 空闲 10 分钟后执行 100 轮开窗、四页切换和关闭。每轮采集关闭后 1 秒，第 1、10、100 轮另外采集 5 秒和 30 秒。**100/100 正常退出**。关闭耗时中位数 136.77 ms、P95 159.42 ms、最大值 184.65 ms。所有关闭后样本都无 Settings 或关联子进程。

Core 冷态为 169 个句柄，关闭后 1 秒的 100 个样本均为 171 个。初始私有提交中位数 2.44 MiB，关闭后 1 秒最高 3.59 MiB，热态早晚段中位数差 +0.55 MiB，采样器检出短时上移。三个关闭后 30 秒检查点分别为 2.52、2.55、2.59 MiB，最终比冷态中位数高 152 KiB，低于规格的 5 MiB 稳定增量门槛。100 轮关闭仅有三个 30 秒稳态点，其余各轮包含短时堆恢复阶段。两项 Windows 常驻句柄维持固定，因此严格冷态相等仍有差额。原始路径为 `build/ui-architecture/phase4-binary-acl-100`。

第 1、10、100 轮开窗前及关窗后 30 秒的 PSS 快照也按句柄值、类型和名称逐项核对。首轮新增 2 个，第 10、100 轮的前后快照均为 171 个，表内无新增或替换。

## 固定 IPC 接收缓冲区

内核追踪在首次管道读阶段捕获到 Core 工作线程经 CRT 堆提交约 520 KiB 的区域。容量和时点与 512 KiB IPC 接收缓冲区相符。改为会话线程独立申请固定虚拟内存区，并在会话线程返回时以 `MEM_RELEASE` 归还。命名管道消息边界和 512 KiB 上限沿用现有协议。Release Core 和设置输入测试已重新编译，IPC 定向回归通过。

修复版六轮四页切换均正常退出。该轮冷态私有提交 2,818,048 字节，关窗后 1 秒最高 2,830,336 字节，差额 12 KiB，第 1、3、6 轮的 30 秒提交均低于冷态。句柄固定为冷态 +2。完整 CTest **48/48**，耗时 81.52 秒。原始数据位于 `build/ui-architecture/phase4-receive-buffer-six`，完整回归见 `build/ui-architecture/receive-buffer-full-regression.log`。

单独的零丢失 ETW 轮确认了实际分配生命周期。在开窗请求后 175.75 ms 观察到一笔 524,288 字节的 `RESERVE COMMIT`。关闭 Settings 时，对同一地址区间观察到 `RELEASE`，距开窗请求 4.277 秒，Core 仍在运行。原始数据位于 `build/ui-architecture/phase4-receive-buffer-etw/core-virtual-events.txt`。

接收缓冲区修复版随后跑满 **100/100** 轮，每轮开窗后切换四页。关闭 P95 为 163.53 ms。关闭后 1 秒的 100 个样本均无 Settings 或关联子进程，句柄计数均为 171。冷态 90 秒窗口的私有提交中位数为 2.45 MiB。关闭后 1 秒最高 2.75 MiB，较冷态中位数高 308 KiB。预热后成对斜率中位数为 0，早晚窗口中位数差 52 KiB，小于冷态区间跨度 108 KiB，采样器没有检出累积增长。第 1、10、100 轮关闭后 30 秒的私有提交分别为 2.54、2.64、2.62 MiB，最终比冷态中位数高 176 KiB。PSS 快照首轮增加两个已归因的 Windows AppCompat 句柄，第 10、100 轮开窗前后无句柄新增或替换。修复版达到正式规格的 100 轮无累积趋势与稳定 Private Bytes 增幅门槛。逐项冷态相等仍有两个 Windows 句柄的固定差值。原始记录和统计位于 `build/ui-architecture/phase4-receive-buffer-100`。
