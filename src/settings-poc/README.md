# WinUI 3 设置原型

原型使用 C++/WinRT、Windows App SDK 2.7.0 和应用本地运行时。它单独构建，产物放进 Core 旁的 `settings-poc` 目录，通过 `Nskry.exe --settings-poc` 从系统托盘打开。默认启动路径使用原生设置。

从命令行启动时，可以用 `Nskry.exe --settings-poc --open-settings` 直接打开预览。

## 构建

使用 Visual Studio 的 C++ 桌面工具链、Windows SDK 10.0.26100.0、MSBuild 和 NuGet CLI。在仓库根目录执行以下命令。Core 使用仓库现有 CMake 构建，以下用 `build/desktop-ui` 作为 Release 输出目录。

```powershell
nuget restore src/settings-poc/packages.config -PackagesDirectory build/ui-architecture/nuget/packages -Source https://api.nuget.org/v3/index.json
MSBuild src/settings-poc/Nskry.Settings.vcxproj /p:Configuration=Release,Platform=x64,SettingsHeap=Default
MSBuild src/settings-poc/Nskry.Settings.vcxproj /p:Configuration=Release,Platform=x64,SettingsHeap=Segment
Copy-Item build/desktop-ui/Nskry.exe build/ui-architecture/winui-poc/Default/Nskry.exe
Copy-Item build/desktop-ui/Nskry.exe build/ui-architecture/winui-poc/Segment/Nskry.exe
```

两种堆设置使用相同的源码、依赖和构建配置，区别为 Settings 可执行文件的 `heapType` 声明。生命周期基准复用生产中的子进程启动、配置协议和关闭逻辑。先构建现有的 `NskryInputSettingsTests` 目标，再执行：

```powershell
build/desktop-ui/NskryInputSettingsTests.exe --measure-companion build/ui-architecture/winui-poc/Default/settings-poc/Nskry.Settings.exe build/ui-architecture/test-profile 30
```

命令用隔离的配置目录输出 CSV。将路径中的 `Default` 换成 `Segment` 可测另一组。原版 Win32 使用 [单独的基线采样脚本](../../tools/measure_native_settings.ps1)。

手动回归时，可用同一个测试程序的 `--preview-companion <Settings.exe> <隔离配置目录>` 启动单窗口预览。它读取该目录下的 `Nskry/config/settings.json`，可检查「跟随系统」、浅色、深色和快捷键的编辑、右键菜单及保存。

## 原型范围

- 常规、外观、输入外观和快捷键通过 Core 保存。切换页面保留编辑内容，「应用」一次提交各页的更改。关闭时可以保存、放弃或继续编辑。
- 常规页的快捷键可以跳到对应项目。快捷键支持录制、手动输入和清除，Core 校验冲突并在录制完成、取消或连接断开后恢复全局快捷键。
- 插件页读取静态安装元数据。「打开插件管理」关闭预览并打开原生插件页，保留所选插件。安装、更新、卸载、插件专用设置和重启继续沿用原生流程。声明式插件设置由后续阶段接入。
- 关于页从 Core 读取应用版本和插件 API 版本。
- WinUI 只出现在该项目。通信及回退约定见 [独立设置进程](../../docs/architecture/settings_process.md)。
