# 独立设置进程

默认托盘入口继续打开原生设置。试验启动参数 `--settings-poc` 将该入口接到应用目录下 `settings-poc/Nscry.Settings.exe`。只有打开设置时才创建子进程、Job Object 和命名管道。启动失败或首屏就绪前退出时回退到原生设置。

| 组件 | 职责 |
|---|---|
| Core 的 `SettingsService` | 持有配置提交事务。校验快捷键，应用系统注册，按已有格式保存，失败时回滚，并在保存后通知本机窗口。 |
| `SettingsEndpoint` | 验证试验协议允许的字段和版本，返回配置、快捷键及已安装插件元数据。对修改检查 revision。热键录入状态属于当前连接，断开时恢复。 |
| `SettingsCompanion` | 合并重复打开，激活现有子窗口，在后台维护单连接。Core 主线程通过消息处理请求。持续空闲时后台线程等待系统事件。 |
| 试验 Settings 客户端 | 异步读取和提交，使用 Core 返回的状态更新页面。读取插件列表走静态元数据。 |

## 通信与回收

- 传输采用 Win32 本地消息模式命名管道。每个消息是一个 UTF-8 JSON 对象，上限 512 KiB。信封含 `protocolVersion`、`requestId`、`method` 与 `payload`。单个连接最多有一条请求等待处理。回复包含 `result` 或结构化 `error`。
- 管道名称每次生成，ACL 使用当前登录会话 SID并拒绝远程客户端。服务端另外校验命名管道对端 PID 与实际启动的子进程匹配。创建暂停的子进程后先加入 Job，再恢复。客户端退出或断线时回收连接，Core 退出时 Job 清理仍存活的试验进程。
- `Hello` 协商版本，`Ready` 表示首屏已经呈现。配置方法为 `GetSettings`、`GetHotkeys`、`ApplySettings`。字符串 revision 由 Core 返回，客户端只需原样带回。窗口效果和输入外观使用独立的 `visuals`、`interaction` 对象，Core 校验字段和值，继续使用现有配置文件及保存事务。
- `BeginHotkeyCapture` 和 `EndHotkeyCapture` 控制当前连接的录制租约。插件页使用 `ListInstalledPlugins` 读取静态元数据。用户点「打开插件管理」后，`OpenPluginManager` 记录所选插件，Core 等预览进程退出后打开原生插件管理页。插件管理操作、专用界面与重启由原有流程处理。
- Core 与客户端的传输逻辑可以独立构建。Windows App SDK 只由试验客户端项目引用。
