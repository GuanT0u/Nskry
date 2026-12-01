# Settings 长期导航基线

应用源码为 `2e98e1c`，使用上一阶段隔离 Core 和 Release x64 应用本地的 WinUI 3 设置。两组使用一致的配置和长截图、录屏插件元数据。每个堆在同一个设置进程中连续切换 250 圈。以下指标为去掉前 10 圈后的结果，末段差值比较后 20 圈和前 20 圈的中位数。

| 默认堆页面 | 切页 P95（ms） | 私有提交中位数（MiB） | 私有提交末段差值（MiB） | 句柄中位数 |
|---|---:|---:|---:|---:|
| Appearance | 40.00 | 99.27 | +5.04 | 953 |
| Hotkeys | 65.28 | 99.38 | +4.97 | 1037 |
| Plugins | 38.65 | 99.31 | +5.02 | 957 |
| General | 35.87 | 99.27 | +4.94 | 953 |

四页同方向增加约 5 MiB。Hotkeys 的句柄峰值需结合离开页面后的快照归因，页面间计数差和会话持续增长属于两项独立观察。切页耗时包含 UI Automation 调用和就绪查询。长期用户节奏场景、线程数和分配栈待补。

逐页 CSV 在 `build/ui-architecture/phase23-default-2e98e1c/four-page.csv`。使用 `python tools/summarize_settings_navigation.py <four-page.csv>` 复算。

| Segment Heap 页面 | 切页 P95（ms） | 私有提交中位数（MiB） | 私有提交末段差值（MiB） | 句柄中位数 |
|---|---:|---:|---:|---:|
| Appearance | 39.63 | 98.89 | +4.35 | 951 |
| Hotkeys | 62.98 | 99.26 | +4.45 | 1035 |
| Plugins | 37.36 | 99.10 | +4.41 | 955 |
| General | 33.14 | 99.07 | +4.38 | 951 |

Segment 组也复现了跨页的私有提交上升和 Hotkeys 的较高句柄数。原始数据在 `build/ui-architecture/phase23-segment-2e98e1c/four-page.csv`。本次每组一条导航会话，无法据此确定无界增长或决定默认堆。

## 默认堆真实节奏会话

采用前述隔离构建，同一个 Settings 进程每 2 分钟完成外观、快捷键滚动及本地热键修改和写回、插件信息、常规、最小化和恢复。两状态之间保留静置。每 5 秒采样。比较 4–8 分钟与最后两个完整操作周期的中位数。

30 分钟完成 360 个设定采样点及 15 次热键写回，单一 Settings 进程正常退出，耗时 176.94 ms。Settings 私有提交从 100.68 增至 103.68 MiB，Core 私有提交从 3.29 到 3.28 MiB。Settings 句柄中位数从 996 到 994.5，线程从 39 到 38。当前记录支持 30 分钟窗口内的私有提交增长，尚无法确认其来源。样本最大延迟 7.04 秒，短时峰值不能仅用定点样本判断。

原始数据在 `build/ui-architecture/phase3-session-30m-2e98e1c`。复算用 `python tools/summarize_settings_session.py <目录>`。
