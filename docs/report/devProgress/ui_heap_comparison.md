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
