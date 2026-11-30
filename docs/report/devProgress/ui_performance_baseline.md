# 设置架构改版的 Win32 基线

原版 A 固定为 `9d59b68` 的 `Nskry.exe`，Release x64，MSVC 19.50.35729、Windows SDK 10.0.26100.0，CMake/Ninja。基线可执行文件 SHA-256 为 `934CA8AA4EB15AB1D368FA133BF8FF720009B402CCD534F2FB64CB69BBC81372`。

设备为 i7-12650H、RTX 4060 Laptop GPU（驱动 32.0.15.9159）、约 15.8 GiB 内存、Windows build 26300.9974、144 Hz。系统还配置了两个虚拟显示适配器。测试在交互桌面、无调试器下进行。使用隔离的 LOCALAPPDATA、空插件目录、停用测试实例的全局热键及启动提示。保留日常系统后台负载。

## 原版运行结果

| 场景 | 样本和结果 |
|---|---|
| Core 空闲 | 121 个样本，间隔约 5 秒，实际跨度 600.013 秒。Core 进程 CPU 累计时间增量为 0 ms（按 Windows 进程计时精度）。私有提交量 2.469–2.574 MiB。 |
| Core 已驻留，首次打开设置 | 254.52 ms。 |
| 原生设置重复打开及关闭 | 100 次，包括首次打开。达到可交互状态 P50 180.49 ms，P95 254.52 ms，最大 467.24 ms。窗口打开时 Core 最大私有提交量 4.090 MiB。 |

可交互状态要求主窗口可见可用、页签已创建，且 UI 线程在限定时间内响应一条空消息。从通过托盘菜单调用 Settings 动作开始计时，包含辅助功能调用和轮询开销。Core 进程在 A 组始终驻留，首开一项只记录单机这次第一次打开原生窗口的成本。重启系统后的冷样本、专用 GPU 内存和显示延迟还没有测量。CPU 样本只覆盖 Core 进程。

原始文件为 `build/ui-architecture/a-release/idle.json` 和 `settings.json`。使用 PowerShell 7 和交互桌面复现：

```powershell
pwsh -NoProfile -File tools/measure_native_settings.ps1 `
  -Executable build/ui-architecture/a-9d59b68/Nskry.exe `
  -OutputDirectory build/ui-architecture/a-release -IdleSeconds 600 -OpenCount 100
```

## 改版前的职责边界

| 路径 | 状态权威与交互 |
|---|---|
| Core → 原生设置 | Core 消息循环持有 `SettingsWindow`。窗口通过同进程回调读取配置、列出插件、提交修改。 |
| 设置提交 | Core 校验快捷键、注册全局快捷键、更新开机启动并保存 JSON。保存失败回滚内存和系统状态。 |
| 插件管理 | Core 注册表保存安装、启用和待重启状态。列出元数据时无需加载 DLL。专用插件设置由宿主在用户主动打开时调用旧插件接口。 |
| 捕获 → 监控 | WGC 回调通过 D3D11 把裁剪后的图像交给监控窗口。窗口呈现并保留最近一帧供重绘和标注。 |
| 固定图 | 每窗拥有一份原始位图，按 Win32 更新事件绘制。缩放、阴影、圆角与原图保存路径分离。 |

原版的行为回归记录见 `build/ui-unify-full.log`（48/48）。测试在这台机器上完成。干净系统和其他 GPU 配置单独列入后续部署或设备验收。
