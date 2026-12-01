# 设置关闭后的资源回收实测

本专项验证同一 Core 二进制下的设置关闭和重复开关。阶段 4 的完整版评估、干净系统和部署验收另行记录。

## 结果

**专项未通过严格的空闲恢复判定。** WinUI 3 子进程回收通过。两个 WinUI 批次均未出现可复现的 Core 私有内存或句柄累积增长，但关闭后 Core 没有完全回到首次打开前的空闲区间。

内存单位为 MiB，依次为私有提交／私有工作集／总工作集。除标明最大值的行外，表中使用 30 轮的中位数。Win32 与 WinUI 的关闭耗时分别指窗口销毁和进程实际退出。

| 指标 | Win32 | WinUI 3 默认堆 |
|---|---:|---:|
| Core 每轮打开前 | 3.60／2.68／19.59 | 2.75／2.03／15.14 |
| Core 打开后稳定值 | 3.63／2.70／19.60 | 3.28／2.60／15.67 |
| Core 操作期实测最大值 | 3.80／2.80／19.74 | 3.76／2.66／15.77 |
| Settings 打开后稳定值 | 无独立进程 | 82.18／32.56／98.45 |
| Settings 操作期实测最大值 | 无独立进程 | 97.68／46.43／119.75 |
| Core 关闭后 1 秒 | 3.63／2.71／19.62 | 2.93／2.04／15.17 |
| Core 关闭后 5 秒 | 3.63／2.71／19.62 | 2.94／2.05／15.17 |
| Core 关闭后 30 秒 | 3.62／2.70／19.61 | 2.94／2.04／15.15 |
| Core 关闭后 30 秒，句柄／GDI／USER | 207／17／8 | 196／10／7 |
| 正常关闭／超时终止／异常退出 | 30／0／0 | 30／0／0 |
| 关闭耗时中位／P95／最大，毫秒 | 29.0／35.8／40.8 | 107.1／133.1／166.9 |

- **子进程**。30 次实际退出码全为 0。三处关闭后采样均无 Settings 或其他归属子进程。采样可能错过在两个 100 ms 采样点之间启动并退出的进程。正常创建的子进程另受 Core 的 Job Object 生命周期约束。 [Microsoft Job Objects](https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects)
- **Core 空闲区间**。WinUI 的两个批次在 30 秒时，私有提交分别有 4/15 和 1/15 次处于首次打开前的连续采样区间，私有工作集和句柄均为 0/15。按每轮打开前的样本及原始空闲波幅判断，合计回到本轮范围的是私有提交 10/30、私有工作集 11/30、句柄 26/30。两批关闭后的私有提交中位数比各自初始中位数高 0.60 和 0.23 MiB，句柄由初始 182 稳定在 196。Win32 的关闭后私有提交中位数两批均高约 1.09 MiB，句柄稳定在 207。
- **累积趋势**。WinUI 两批预热后的私有提交、私有工作集和句柄均未触发预设增长判定。Win32 两批的私有提交和私有工作集均触发了小幅增长信号。私有提交的早晚窗口中位差分别为 0.16 和 0.25 MiB，私有工作集分别为 0.13 和 0.12 MiB。句柄没有同步增长。已定位原生控件及输入组件的首次初始化，尚无分配栈可确认这段小幅内存走势的具体来源。Windows 共享页可能保留在系统缓存，表中总工作集未跨进程相加，也未将 Core 残留的私有提交归为共享缓存。
- **WinUI 四页循环单测**。同一 Settings 进程完成 30 圈、120 次切页。常规页第 1 圈至第 30 圈，私有提交从 94.34 增到 97.59 MiB，私有工作集从 43.84 增到 47.29 MiB。操作期页采样的私有提交最大 97.66 MiB，关闭后 129.4 ms 正常退出。这是短期导航观测，无法判定长会话是否进入稳定平台。

本地结果目录为 `build/ui-architecture/settings-resource-recovery-2e98e1c`。其中 `samples.csv` 保存各时点各进程，`rounds.csv` 保存退出时序和退出码，`actions.csv` 保存逐轮操作，`four-page.csv` 保存独立循环，`summary.json` 给出分批区间和逐轮统计。另保留 `settings-resources-2e98e1c` 下原版托盘预试的 5 轮完整记录。

## 被测构建

- 分支 `feature/scrying-showcase`，应用源码提交 `2e98e1c8d88e10fdbb5eb0a71e97b488ac1f088b`。
- Windows build `26300.9974`、Intel Core i7-12650H、同一交互式桌面。两组主程序均为同一份 Release x64 测试构建，SHA-256 为 `203CF7D254E4B365EFFD6CE1D5DE8AA5F5FCDF9ED408753BEE05B577A134B717`。
- WinUI 客户端从原版 Release x64 产物复制，SHA-256 为 `5DD42A9A44C83F59D50E5436F42D1B4BB5C874D1E3982A13E84D4A2DAEA04410`。检查了嵌入的 PE manifest，没有 Segment Heap 声明。
- 插件为长截图 0.6.2 和录屏 0.5.0。各批使用相同的英文浅色设置，关闭登录启动、提示和通知，清空全局热键。

## 复现

在桌面已解锁的 Windows 会话中退出现有 Nskry，使用 64 位 PowerShell 7 从仓库根目录运行。构建命令需要 Visual Studio x64 工具链、CMake 和 Ninja。脚本通过各批独立的 `LOCALAPPDATA` 启动实例，不读取日常配置。两组使用同一个 Release x64 Core，WinUI 组传入 `--settings-poc`，使用原版默认堆设置程序。

```powershell
$packages = @(
    'build/verify-translation/plugins/nskry-scroll/package'
    'build/verify-translation/plugins/nskry-record/package'
)
$fixture = 'build/ui-architecture/settings-fixture-2e98e1c-replay'
$run = 'build/ui-architecture/settings-resources-2e98e1c-replay'
& tools/build_settings_resource_fixture.ps1 -Commit 2e98e1c `
    -OutputDirectory $fixture `
    -SettingsDirectory build/ui-architecture/winui-poc/Default-feature-parity/settings-poc
& tools/measure_settings_resources.ps1 `
    -Executable "$fixture/bin/Nskry.exe" -FixtureOpenCommand `
    -BuildCommit 2e98e1c8d88e10fdbb5eb0a71e97b488ac1f088b `
    -OutputDirectory $run -PluginDirectories $packages `
    -RoundsPerBatch 15 -BaselineSeconds 90 -FourPageLoops 30
python tools/summarize_settings_resources.py $run
```

用不同的输出目录重测。脚本记录构建和插件清单哈希、初始配置以及各批进度。测量期间避免切换桌面会话或在被测窗口内手动操作。

## 口径

- 顺序为 Win32、WinUI、Win32、WinUI。每批新起同一个构建的 Core，连续开关 15 次；两批之间重新建立空闲基线。两边都有相同的长截图、录屏插件目录，均按需加载；不点击插件专用 UI、不写入设置。
- 达到托盘就绪后等 3 秒，再每秒采样 1 次，持续 90 秒。每轮打开前再取 0、0.5、1 秒三个 Core 样本的中位数作为本轮参考。打开设置窗口后取就绪后 1、1.5、2 秒的样本。两组调用同一个 `core.settings` 命令，走常规 → 窗口效果／外观 → 快捷键 → 插件 → 常规，在快捷键页翻下一页再翻回。各前端保留真实默认窗口尺寸，滚动操作以页面为单位。
- 操作期间每 100 ms 采各进程一次，峰值按这些离散样本统计。关闭统一向实际设置窗口发送 `WM_CLOSE`。关闭后采样从请求发出起算，在 1、5、30 秒各取一次；`ActualMs` 保留调度误差。Win32 记录窗口销毁，WinUI 通过打开实际 Settings 进程同步句柄获知退出并读退出码。5 秒仍存活时先保存样本，再由工具终止本轮子进程并区分记录。
- 采样用 `PROCESS_MEMORY_COUNTERS_EX2` 读取私有工作集、总工作集和私有提交，另取进程句柄、GDI、USER。进程树按 PID 和创建时间在采样点核对，曾见过的子 PID 会继续跟踪，防止漏计父进程退出后的存活进程。带 `absent` 的行表示该角色当时没有存活对象。合计只加同一采样时刻的私有指标，CPU、系统文件缓存、DWM 等共享进程内存不加到 Nskry 私有统计。
- 开始前同批样本的最小值至最大值是原始空闲区间，区间全宽也是本轮关闭前后差值的波动容差。两种返回率分别计算。趋势剔除每批前 3 轮预热，使用第 4–15 轮的两点斜率中位数，再核对最后 5 轮与第 4–8 轮的中位差是否大于该批空闲波幅。只在两批重复出现时认定增长信号可复现。
- 四页循环单独新启 WinUI。一次打开后在外观、快捷键、插件、常规间循环 30 次，保留每次页面就绪和采样数据。它不参加 60 轮开关对照，也不替代阶段 4 的 1000 次导航压力测试。

API 口径见 [Microsoft 的进程内存计数定义](https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-process_memory_counters_ex2)。

原版托盘预试中，Windows 菜单的可访问性对象有时在调用前失效。完整长测使用从指定提交导出的临时 Core 源码，只在它的窗口消息处理中增加调用同一 `core.settings` 命令的测试入口。产品源码和发行二进制不受影响，`fixture.json` 保存原始及测试源码的哈希、完整新增代码和二进制哈希。本专项覆盖设置资源生命周期。托盘端到端交互延迟继续以原版测试为准。若本机托盘自动化稳定，也可对原始构建省略 `-FixtureOpenCommand` 重跑。

## 句柄归因

另用只读的 Windows Process Snapshotting API，在抽中的时刻保存 Core 句柄类型和模块列表。快照时间与对应原样本的误差保留在 `handle-observations/index.csv`，没有在退出阶段持有 Job 句柄。快照依然可能无法读取部分对象的类型。 [Microsoft PSS 句柄快照](https://learn.microsoft.com/en-us/windows/win32/api/processsnapshot/ns-processsnapshot-pss_handle_entry)

- 第一批 WinUI 第 14 轮，Core 从打开时的 **205** 降到关闭 30 秒后的 **196**。净减少 4 个 Event 和各 1 个 File、IoCompletion、Job、Process、Thread。定位到了这一轮伴随独立设置会话创建的对象。
- 第二批 WinUI 第 1 轮，Core 的基线、打开和关闭 30 秒后分别为 **182、206、198** 个句柄。关闭后 Job、Process、File、额外 ALPC Port 和部分同步句柄消失。相对初始基线保留的 16 个计数里，有线程池工厂、完成端口、等待与定时对象。4 个对象的类型未读到，当前数据未定位私有内存的分配调用栈。此处 Core 模块列表没有新增 DLL。
- 第二批 Win32 第 1 轮，Core 从 **182** 到关闭后的 **209** 个句柄。关闭 30 秒后仍看得到 `comctl32.dll`、`TextShaping.dll`、`textinputframework.dll` 和 `CoreMessaging.dll`，符合原生设置在 Core 进程内初始化控件和文字输入栈的行为。第 9、13、14 轮的关闭后快照均为 **207** 个句柄。

手动取单个隔离 Core 的快照时，在 Visual Studio x64 工具环境中运行以下命令。正式计时以外的诊断复测也可向主脚本传入 `-HandleInventoryExecutable`，由脚本按阶段取快照。

```powershell
cl.exe /nologo /std:c++20 /EHsc /Fo:build/settings_handle_inventory.obj `
    /Fe:build/settings_handle_inventory.exe tools/settings_handle_inventory.cpp
& build/settings_handle_inventory.exe $testCorePid > build/settings-core-handles.csv
```
