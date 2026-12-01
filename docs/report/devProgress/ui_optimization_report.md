# UI 性能优化试验

## 复用 WinUI 导航外层控件

源码确认 Settings 每次切页复用页面主体，同时重建 ScrollViewer、页标题和「应用」按钮。候选只把这些控件保留在当前 Settings 会话，切页时更新现有控件和页面内容。仍使用默认堆、同一个隔离 Core、相同插件和 250 圈操作。候选源码补丁和二进制哈希见 `build/ui-architecture/phase5-shell-candidate/candidate.patch` 和同目录的 `metadata.json`。

| 页面 | 切页 P95，原版 → 候选（ms） | 早末段私有提交差值，原版 → 候选（MiB） |
|---|---:|---:|
| 外观 | 40.00 → 31.26 | +5.04 → +5.36 |
| 快捷键 | 65.28 → 56.17 | +4.97 → +5.38 |
| 插件 | 38.65 → 31.69 | +5.02 → +5.40 |
| 常规 | 35.87 → 27.08 | +4.94 → +5.40 |

候选完成 1000 次切页和正常退出。开关复测按原版、候选、候选、原版交替各 10 次，40 次均正常退出。两批就绪时间中位数原版为 328.92、321.62 ms，候选为 335.49、320.69 ms。关闭中位数四批均约 122 ms。

结论是暂不合入。切页 P95 有下降，但每个版本只有一次千次导航会话，且私有提交增长没有减少。候选的活跃快捷键页句柄中位数仍为 1036，其他页面为 952–956。直接复用外层控件不足以解释或消除两个资源现象，生产代码已恢复到当前基线。

原始目录为 `build/ui-architecture/phase23-default-2e98e1c`、`build/ui-architecture/phase5-shell-candidate` 和 `build/ui-architecture/phase5-shell-startup`。三组分别对应导航基线、候选长测及交替开关。

## Hotkeys 页句柄诊断

用原版默认堆单独跑 12 圈，在第 1 和第 12 圈对各页取 Settings 进程 PSS 快照。两圈的外观／快捷键／插件页句柄分别为 **946／1033／957** 和 **955／1039／959**。快捷键页相对离开后多出的 77 和 80 个句柄在两圈均为 Event 类型。这个证据将主要差异定位到页活跃期间的事件对象。单靠对象类型仍无法确认它们由文本输入控件、自动化提供程序或其他组件中的哪一处创建。

快照与正式对照分开，原始数据见 `build/ui-architecture/phase6-hotkeys-inventory`。复用上一轮默认堆命令，改为 `-RoundsPerBatch 1 -BaselineSeconds 0 -CloseSampleSeconds 5 -FourPageLoops 12` 并传 `-HandleInventoryExecutable <PSS 工具路径> -NavigationHandleInventory`。采样已验证窗口正常关闭。下一轮归因需要对比等量快捷键数据下的文本编辑器和自动化访问，保留现有录制、滚动及草稿工作流。
