# WinUI 3 堆对照首轮

Release x64，设置代码基线 `2e98e1c`。从实际可执行文件提取 manifest，默认组无 heapType，另一组声明 SegmentHeap。尚未用运行时堆诊断确认各堆实例。两个构建哈希在各自导航目录的 metadata.json。

每批 15 次，默认／Segment／Segment／默认。下表每格为中位数／P95／最大值。内存在收到 Ready 时采样。

| 批次 | 就绪（ms） | 退出（ms） | 私有提交（MiB） | 私有工作集（MiB） |
|---|---:|---:|---:|---:|
| 默认 1 | 290.94／324.55／366.49 | 91.80／96.81／105.91 | 74.68／75.58／75.66 | 26.15／26.71／26.95 |
| Segment 2 | 292.05／413.58／428.51 | 91.46／107.83／107.84 | 76.36／78.13／79.43 | 26.84／28.18／28.60 |
| Segment 3 | 291.99／344.63／414.02 | 91.70／92.69／93.05 | 76.42／78.95／79.15 | 26.74／28.32／28.38 |
| 默认 4 | 305.83／425.55／458.63 | 91.50／107.27／107.82 | 75.36／77.33／77.67 | 26.30／27.86／27.94 |

60 次均正常退出。Segment 的就绪时私有提交在两批均高于默认组，切页结果见 [导航基线](ui_navigation_stress.md)。当前证据不足以启用 Segment Heap，继续默认堆。冷启动、稳定会话、快捷键编辑和长会话还需同口径复测。

原始 CSV 在 `build/ui-architecture/phase2-startup-2e98e1c`。使用 `NskryInputSettingsTests.exe --measure-companion <Settings.exe> <隔离配置目录> 15`，按上表顺序替换 Settings.exe。

## 同一构建的对照方法

独立构建的混合长会话各采集 360 个时点，均完成 15 轮操作并正常退出。下表为 Settings 等负载窗口中位数的晚段减早段，结果用于观察。

| 堆声明 | 私有提交变化 | 私有工作集变化 | 句柄变化 | 关闭耗时 |
|---|---:|---:|---:|---:|
| 默认 | +8.77 MiB | −5.75 MiB | +35 | 235.55 ms |
| Segment | +1.26 MiB | −6.61 MiB | +8 | 288.64 ms |

默认与 Segment 轮次分别有 7 和 34 个未聚焦静置采样点。除二进制差异外，两轮桌面状态也不同。原始记录位于 `build/ui-architecture/phase2-session-{default,segment}-30m-2e98e1c`。

复核首轮产物时发现，独立构建的两组程序在 `.text` 和 `.rdata` 等区段也有差异。首轮结果保留供观察，无法单独归因于堆配置。后续对照复制默认堆的完整运行目录，通过 Windows SDK 的 `mt.exe` 只修改 Settings 可执行文件嵌入的 manifest：

```powershell
$root = 'build/ui-architecture'
$source = "$root/settings-fixture-release-2e98e1c/bin"
$segment = "$root/settings-segment-replay"
# 在 PowerShell 7 中运行，$mt 指向 Windows SDK 的 mt.exe。
& tools/build_settings_heap_fixture.ps1 -SourceDirectory $source -OutputDirectory $segment -ManifestTool $mt
```

脚本回读嵌入的 `heapType` 并逐段核对 PE 哈希，实际比较产物仅 `.rsrc` 改变。两组 `.text` 的 SHA-256 均为 `070d1f15b5fca1317139c237a812a18dba7610367980214a3d172fc0a8800ba6`。`heap-fixture.json` 保留完整哈希。运行时堆类型还需通过堆诊断确认。启动轮次仍采用每批 15 次的默认／Segment／Segment／默认顺序，两组的混合长会话各运行 30 分钟。

```powershell
$startup = New-Item -ItemType Directory "$root/heap-startup-replay"
$profile = New-Item -ItemType Directory (Join-Path $startup.FullName 'profile')
$batch = 0
foreach ($fixture in $source, $segment, $segment, $source) {
    $batch++
    & build/verify-translation/NskryInputSettingsTests.exe --measure-companion `
        "$fixture/settings-poc/Nskry.Settings.exe" $profile.FullName 15 > (Join-Path $startup.FullName "batch-$batch.csv")
    if ($LASTEXITCODE -ne 0) { throw "Startup batch $batch failed." }
}
```

长会话复用真实操作采样脚本。 [复现命令](ui_performance_execution.md)

### 同一构建的启动结果

每格为中位数／P95／最大值。私有指标在收到 Ready 时采样。

| 批次 | 就绪（ms） | 退出（ms） | 私有提交（MiB） | 私有工作集（MiB） |
|---|---:|---:|---:|---:|
| 默认 1 | 319.78／413.62／444.23 | 92.27／107.58／107.77 | 75.26／78.17／78.36 | 25.99／27.70／28.13 |
| Segment 2 | 338.19／461.65／535.52 | 92.26／107.34／107.78 | 76.25／79.06／79.18 | 26.57／28.27／28.36 |
| Segment 3 | 319.74／369.53／412.54 | 91.70／107.26／107.46 | 76.13／76.80／77.03 | 26.52／27.24／27.52 |
| 默认 4 | 320.20／412.16／412.22 | 91.63／116.02／135.51 | 75.11／78.09／78.25 | 26.18／27.77／28.00 |

60 次退出码均为 0。两批 Segment 的就绪时私有提交中位数均略高于两批默认堆，启动尾延迟在不同批次有波动。当前继续使用默认堆。原始 CSV 位于 `build/ui-architecture/phase2-manifest-only-startup`。

### 同一构建的 30 分钟混合会话

两轮各有 360 个采样点和 15 个完整操作周期。第 4–8 分钟和第 26–30 分钟各有 48 点，两组在这些点上的操作和窗口状态逐点匹配。下表为各窗口内的 Settings 中位数。

| 指标 | 默认 | Segment manifest |
|---|---:|---:|
| 私有提交早段 → 晚段 | 102.16 → 110.94 MiB | 92.88 → 94.47 MiB |
| 私有提交晚段减早段 | +8.77 MiB | +1.59 MiB |
| 私有工作集早段 → 晚段 | 51.32 → 45.57 MiB | 41.55 → 43.08 MiB |
| 句柄早段 → 晚段 | 966 → 1001 | 965 → 992 |
| 关闭到退出 | 235.55 ms | 214.23 ms |

两轮均正常退出，关闭后 1／5／30 秒均未发现 Settings 或其他归属子进程。同两个窗口内 Core 私有提交变化分别为 +0.02 和 +0.02 MiB，Core 句柄各自保持 205 和 211。15 次快捷键保存的 Settings CPU 时间中位数／P95／最大值分别为默认 46.88／67.19／78.12 ms、Segment 62.50／78.12／78.12 ms。全程未聚焦静置采样点分别为 7 和 23，两个对照窗口虽逐点匹配，进入窗口前的状态和测试顺序仍有差异。

此轮 Segment manifest 组晚段私有提交低 16.46 MiB，支持继续验证长会话收益。正式堆配置维持默认，当前只有一对同构建长测，缺少交换顺序的重复试验及运行时堆类型确认，启动样本也未观察到私有内存收益。原始目录为 `build/ui-architecture/phase2-session-default-30m-2e98e1c` 和 `build/ui-architecture/phase2-session-segment-manifest-only-30m-2e98e1c`。

### 逆序复测与进程堆验证

复测顺序为 Segment、默认。两组各完成 360 点、15 个混合操作周期，关闭后 1／5／30 秒均无 Settings 或归属子进程。第 4–8 分钟及第 26–30 分钟按原口径统计。

| 指标 | 默认 | Segment |
|---|---:|---:|
| Settings 私有提交早段 → 晚段 | 100.97 → 112.95 MiB | 93.98 → 95.88 MiB |
| Settings 私有提交增量 | +11.98 MiB | +1.89 MiB |
| Settings 私有工作集早段 → 晚段 | 50.23 → 37.51 MiB | 28.08 → 28.34 MiB |
| Settings 句柄早段 → 晚段 | 968 → 991 | 991 → 1003 |
| 关闭到退出 | 370.63 ms | 336.75 ms |

两轮各有 16 个未聚焦静置采样点。仅取操作时点和窗口状态相同的样本，早段 45 对、晚段 32 对，晚段私有提交仍是默认 112.93 MiB、Segment 95.93 MiB，相差约 17.00 MiB。两个 Core 的句柄中位数均保持 205，私有提交变化分别为 +0.03 和 −0.02 MiB。首次尝试回退到 Win32，保留为无效批次；以上数字来自普通交互式桌面权限下成功运行的两轮。原始数据见 `build/ui-architecture/phase2-reverse-{segment,default}-30m-interactive-2e98e1c`。

单独使用微软 x64 CDB 10.0.26100.9457 对同哈希的实际程序执行只读诊断。按 `_PEB.ProcessHeap` 地址匹配 `!heap` 类型，默认组为 **NT Heap**，Segment 声明组为 **Segment Heap**。后者还存在其他 NT Heap 实例。日志及程序哈希见 `build/ui-architecture/phase2-runtime-heap-{default,segment}-2e98e1c`。 [调试器说明](https://learn.microsoft.com/en-us/windows-hardware/drivers/debuggercmds/-heap)

### 稳定首屏

用同一构建按默认、Segment、Segment、默认各跑 10 次，Ready 后等待 2 秒再采样。40 次均正常退出。每格为中位数／P95／最大值。

| 批次 | 就绪（ms） | 关闭（ms） | 私有提交（MiB） | 私有工作集（MiB） |
|---|---:|---:|---:|---:|
| 默认 1 | 305.87／349.34／367.50 | 107.15／131.64／139.16 | 81.39／82.49／82.49 | 31.98／32.23／32.23 |
| Segment 2 | 313.30／340.61／343.43 | 114.84／137.10／137.12 | 81.38／81.92／82.21 | 31.18／31.38／31.41 |
| Segment 3 | 299.07／392.09／413.21 | 121.06／122.56／122.91 | 81.38／82.06／82.58 | 31.29／31.41／31.43 |
| 默认 4 | 308.19／329.64／335.14 | 108.65／122.56／122.69 | 81.96／82.78／82.95 | 32.12／32.63／32.75 |

用上文启动命令，把 `--measure-companion` 改为 `--measure-companion-stable`，每批轮数改为 10。原始 CSV 位于 `build/ui-architecture/phase2-stable-heap-abba-2e98e1c`。

**当前维持默认堆。** Segment 在两对 30 分钟混合会话都减少约 16–17 MiB 的晚段私有提交。稳定首屏两种堆的私有提交相近，两组都高于建议值。40 次稳定首屏轮中，Segment 的关闭中位数略高。交互时延和阶段 4 正式采用门槛仍待完整验收。
