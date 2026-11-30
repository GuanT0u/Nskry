# Nskry UI 架构升级与性能优化开发规范

> 文档类型：Coding Agent Development Context / Implementation Specification  
> 状态：产品方向已确认；框架正式采用须通过 PoC 验收  
> 适用范围：Nskry Core、Settings、PiP/Monitor、Pin、相关插件设置接口  
> 仓库：https://github.com/GuanT0u/Nskry  
> 日期：2026-11-30

## 0. Agent 阅读须知

本文整合两轮产品与技术讨论，是在现有 Nskry 项目及原有插件化规划基础上的增量升级，而非重写项目的指令。开始前先阅读仓库现有 `doc/`（或实际文档目录）、构建配置、配置服务、插件 ABI、窗口实现、测试与近期变更，记录当前分支和 commit。本文提及的源码路径、现状与潜在瓶颈来自此前公开仓库分析，可能与当前 HEAD 不完全一致；以实际代码与测量为准，不要把候选优化当成已证实的缺陷。

**已确认的方向：** 长期运行 UI 性能优先；低频设置 UI 可在受控的短期资源预算内获得更好的视觉体验；采用 Core + 按需 Settings 双进程隔离方向；WinUI 3 C++/WinRT 仅在验证通过后成为正式设置前端。PoC 仅比较 A（当前 Win32）和 B（WinUI 3 + C++/WinRT），不开发 C#、WPF、Qt、WebView2 或其他框架的对照原型。B 内部允许测试 Segment Heap 开关。

**不可破坏：** 现有功能、热键、配置语义、插件安装与启用行为、截图/钉图原始像素、捕获正确性和现有兼容性承诺。保留用户已有修改，不进行无关重构，不擅自改变默认捕获帧率或视觉选项，不用伪造测量结果证明优化成功。

## 1. 产品理念与 UI 分级

Nskry 的轻量化由架构和资源生命周期保证，而非要求所有 UI 都牺牲视觉质量。遵循：

- **Zero Cost When Unused**：未使用功能不得产生非必要持续开销；这里是设计目标，不代表 OS、IPC 或基础管理成本绝对为零。
- **Performance First for Persistent Features**：长期运行的窗口优先保证低 CPU/GPU/RAM、低延迟与稳定性。
- **Premium Experience on Demand**：低频设置界面允许增加受控的临时开销，以改善视觉和可用性。
- **Performance over Memory Numbers**：实际交互流畅度优先于任务管理器数字；禁止通过工作集裁剪掩盖问题。
- **Isolation over Workarounds / Framework Independence**：UI 框架是可替换实现，不成为 Core 的运行时依赖。
- **Predictable Resource Lifetime**：开销有明确边界和可预测上限；`Installed != Loaded`、`Loaded != Active`、`Closed = Releasable`。

| 等级 | 场景 | 主要目标 | 策略 |
|---|---|---|---|
| L0 | Tray、热键、Core、插件管理核心 | 最小常驻开销 | 原生、事件驱动、禁止预加载设置运行时 |
| L1 | PiP/Monitor、Pin | 最低持续渲染开销、稳定低延迟 | 原生渲染；静态与动态内容分别优化 |
| L2 | 截图选区、标注、交互工具栏、OCR 结果 | 快速响应、稳定交互 | 保留原生路径，以实测优化 |
| L3 | Settings、插件管理、个性化、About、更新 | 视觉、可用性、流畅度 | 独立按需进程，允许有限临时资源成本 |

不将 L3 框架引入 L0–L2；不为设置界面现代化重写截图、监控或钉图。

## 2. 总体架构

```mermaid
flowchart TB
    subgraph Core["Nskry.exe · 常驻 C++ / Win32"]
        Tray[Tray / Hotkeys]
        Capture[Capture / PiP / Pin / Annotation]
        Plugins[Plugin Runtime / Operations]
        Config[Settings Service / Configuration Authority]
        Life[UI Lifecycle Manager]
        IPC[Versioned IPC Server]
        Tray --> Life
        IPC --> Config
        IPC --> Plugins
        Config --> Capture
    end
    subgraph Settings["Nskry.Settings.exe · 按需启动"]
        UI[WinUI 3 C++/WinRT Candidate]
        VM[Presentation / View Models]
        Client[IPC Client / DTO]
        UI --> VM --> Client
    end
    Life -. Start / Activate / Exit .-> Settings
    Client <-->|Named Pipe| IPC
```

### 2.1 模块边界

- Core 保持现有 C++/Win32 及原生捕获、渲染技术栈；禁止链接或初始化 Windows App SDK/XAML/WinUI 3，仅为设置进程保留必要的启动、配置及 IPC 支撑。
- Settings 负责展示、导航、输入校验提示、预览、操作反馈；不持有捕获会话、Core GPU device、插件 DLL 实例，不直接写入 Core 管理的配置或直接执行安装操作。
- Core 是配置及运行状态的唯一权威来源。优先复用已有服务，先将 Win32 UI 内嵌的业务逻辑抽出，不另建平行的配置系统。
- 公共 contract 只包含协议、DTO、错误码、版本与 schema 等；不引入 WinUI 类型、控件、平台对象引用或大型跨进程图像对象。
- 对外操作由 Core 业务服务完成，不能在 IPC handler 中复制业务逻辑。设置窗口退出不能中断正在提交的安全持久化操作、插件安装或更新事务。
- 现有 Win32 Settings 保留作为迁移基线与明确回退路径；正式发布不要求长期维护多个完整前端。架构应允许替换 Settings 实现而不改动 Core 业务模块。

### 2.2 IPC 设计（建议 Named Pipe，优先复用已有 IPC 能力）

采用本地、异步、版本化、受约束的请求/响应协议。JSON UTF-8 + 长度前缀是可选的初始实现，不强制引入额外大型依赖。至少实现：

| 能力 | 示例接口（实际命名遵循仓库规范） |
|---|---|
| 握手及能力协商 | `Hello`, `GetCapabilities` |
| 配置读取与更新 | `GetSettings`, `ApplySettings` |
| 热键 | `GetHotkeys`, `UpdateHotkey` |
| 插件元数据与配置 | `ListInstalledPlugins`, `GetPluginSettingsSchema`, `GetPluginSettings`, `ApplyPluginSettings` |
| 插件操作 | `InstallPlugin`, `EnablePlugin`, `DisablePlugin`, `UninstallPlugin` |
| 更新及状态 | `CheckForUpdates`, `GetOperationStatus`, `SubscribeEvents` |
| 生命周期 | `ActivateSettings`, `RequestShutdown`（也可通过等效控制通道实现） |

协议建议包含 `protocolVersion`、`requestId`、`method`、`payload`、结构化错误；配置更新携带 revision 或等价冲突检测。Core 校验权限、范围、热键冲突和插件依赖；失败必须有明确结果，不允许 UI 显示成功而 Core 未生效。配置提交应原子化，遵循现有持久化格式及迁移规则。

IPC 必须有限消息大小、有限并发与队列、取消/超时、断线清理。事件仅在 UI 连接时按需订阅，避免 Core 高频轮询；频繁状态事件合并，禁止同步等待 UI 或将 I/O 阻塞捕获/热键消息循环。Pipe 使用明确的当前用户/会话访问控制，拒绝远程及不受信任连接；验证消息结构、路径与操作权限，敏感配置不得写日志。不要把同一用户下的 IPC 当成完整安全沙箱，也不应因此增加管理员权限。版本不兼容时显示明确错误或采用受控回退。

## 3. Settings 生命周期管理

Core 中实现小型、事件驱动的 `UI Lifecycle Manager`（名称可适配现有代码）。不引入额外常驻服务或高频 watchdog。

```text
Stopped -> Starting -> Connected/Visible -> Closing -> Stopped
                   \-> Failed -> Stopped
```

| 事件 | 预期行为 |
|---|---|
| 启动 Core | 不启动 Settings、不初始化 WinUI Runtime |
| 首次打开设置 | 安全启动指定绝对路径的 Settings 可执行文件，异步等待握手 |
| 连续点击 / 已打开 | 合并启动请求；激活现有窗口，不产生重复实例 |
| 最小化 | 停止非必要动画、预览、计时器及订阅活动；保留必要状态 |
| 恢复 | 恢复必要资源，获取最新配置/状态 |
| 关闭窗口 | 正常完成已提交操作的确认、取消未完成 UI 任务、解除订阅、退出进程 |
| Settings 崩溃 | Core 清理会话、句柄和订阅；截图/Pin/PiP/热键继续可用 |
| Settings 退出超时 | 记录异常，有限等待后仅终止对应 Settings 进程，不误杀 Core 或其他实例 |
| Core 退出/崩溃 | Settings 正常退出或经父进程生命周期绑定清理，不遗留孤儿进程 |

可研究 Windows Job Object + `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`，确保句柄所有权、进程加入时机、已有 Job 嵌套兼容性与失败回退正确；正常关闭不要依赖强杀。启动/退出等待不得阻塞 Core UI/捕获线程。Core 不缓存 Settings 进程内的页面/纹理/对象引用。默认不预热、不关闭到托盘、不延时保活；只有用户明确批准且测量有收益才考虑改变此策略。

对尚未保存的编辑遵循现有 Apply/Cancel 语义；若有未提交更改，关闭时明确处理，不因超时机制丢失已确认配置。Core 所有长任务独立于 UI 连接存活；UI 重开可查询任务状态。

## 4. PiP / Monitor：性能优先

此前分析表明项目采用 WGC + D3D11 + DXGI，具备 GPU 裁剪、事件驱动捕获、交换链及部分隐藏跳过机制。以下是优化候选，不代表每项都必须修改。先定位真实调用路径、资源所有权和线程同步方式。

| 优先级 | 候选 | 约束 |
|---|---|---|
| P0 | 减少 `RenderFrame` 一类路径的重复 GPU 纹理复制、无意义中间缓存 | 保留最新帧、恢复、标注及并发正确性；不引入 CPU readback |
| P0 | 将逐帧创建 RTV 等资源移出热路径 | 随交换链 buffer、resize、device lost 正确重建；释放旧 back buffer 引用 |
| P0 | 检查隐藏时是否仅跳过 Present 而上游仍捕获/裁剪 | 对无其他消费者的会话按需暂停或停止上游；恢复立即获取新帧 |
| P1 | 最新帧优先、有界队列、避免捕获回调被 Present 阻塞 | 正确处理 GPU 同步、frame pool 生命周期与丢帧策略 |
| P1 | 自适应帧率、按需提交 | 保留用户选择、现有默认值与高帧率场景；不得改变捕获语义 |
| P1 | Shader 预编译与设备级公共资源复用 | 保持设备兼容、构建可复现；避免新增长期闲置 GPU 资源 |
| P1 | 评估 DXGI frame latency waitable object 等调度机制 | 只在兼容且实测改善时采用 |
| P2 | 工具栏等 GDI 缓冲和绘制资源复用 | 有明确生命周期与缓存上限 |

建议可选状态策略：视频/游戏 60 FPS 或用户指定；普通应用可选择 30 FPS；静态内容尽量依据源帧更新而非重复提交；隐藏/最小化时停止显示链，必要时暂停源捕获。WGC 不保证所有静态源完全没有更新事件；不能每帧把图像读回 CPU 比较，也不能把只限制 Present 等同于上游已节省资源。

至少验证：1080p/1440p/4K、单/多个窗口、静态/动态源、60 FPS、隐藏恢复、缩放、源关闭、DPI/多屏、设备重建及游戏并发；关注 CPU、GPU engine、显存、捕获到显示延迟、呈现帧率、p95/p99 帧时间、丢帧、队列峰值和纹理复制次数。若无收益或正确性退化，回退该项而不是强行迁移技术。

## 5. Pin：静态内容按事件绘制

保留 Win32/GDI/GDI+ 原生路线。只有大图缩放等场景确认 GDI 是瓶颈，才评估局部按需 Direct2D，不能默认全面 GPU 化。

| 优先级 | 候选 |
|---|---|
| P0 | 复用绘制 DC/back buffer（尺寸变化才重建），遵守 GDI SelectObject/恢复/删除顺序 |
| P0 | 静态窗口无周期性整图重绘；状态变化才 invalidation |
| P0 | 审计原始位图、中间缓冲、缩放缓存和标注副本，减少不必要的整图复制 |
| P1 | Dirty Rectangle / clip region；原尺寸快速路径；避免无意义重采样 |
| P1 | 连续拖拽/缩放使用快速采样，交互完成后高质量绘制 |
| P1 | 标注编辑器、预览及工具资源按需创建/释放 |
| P2 | 工具栏仅状态变化时更新；限制各窗口和全局缓存预算 |

32-bit 位图单份像素理论内存为 `width * height * 4` 字节：1080p 约 7.91 MiB、4K 约 31.64 MiB、8K 约 126.56 MiB，实际还包含 stride、缓冲、合成等。不要为了减少分配而无界保留大图缓存；关闭窗口时释放图像资源及 GDI 对象。测试多个大图、长时间静置、缩放、透明度、置顶、穿透、编辑与保存、反复开关、GDI/USER handles 和内存。

### 5.1 长期窗口视觉策略

保留既有阴影、圆角和缓存限制；检查此前分析提及的 32 MiB 阴影缓存预算是否仍存在。可在不破坏当前配置的前提下设计 Performance（默认或映射现有默认）、Balanced、Visual 三档；如果已有更合适的设置模型，优先复用，不重复制造开关。Performance 无额外装饰，Balanced 优先低成本系统效果，Visual 允许受控自定义效果。所有效果仅作用于呈现层，不得污染截图、OCR、保存或剪贴板原始像素。不得为静态窗添加持续动画或高成本实时模糊。

## 6. WinUI 3 Settings 技术规范

### 6.1 选型边界

仅对独立 Settings 进程尝试 WinUI 3 + C++/WinRT，采用受支持的稳定 Windows App SDK，固定 SDK、工具链和依赖版本。先验证实际目标 Windows 版本、x64/其他已有架构、安装方式、Runtime 依赖和无网络安装需求；不盲目追最新，不降低现有 Core 兼容性。若现代 UI 无法兼容某个现有支持环境，保留原生回退，并在正式采用前报告。

选择 C++/WinRT 可避免为设置进程引入 .NET 托管运行时，但原生 XAML、COM/WinRT 引用循环、缓存和 GPU 资源问题仍然可能存在。不能把 C++ 视为天然无泄漏或保证更快。不得开发 C# / WPF 对照组。

### 6.2 内存诊断与反模式

区分真正泄漏（对象/资源失去可释放性）、内存碎片、框架缓存、私有提交内存、工作集驻留及 GPU allocation。仅观察任务管理器 RAM 不足以认定泄漏；内存预热后进入稳定平台与持续无界增长不是同一种问题。

**禁止生产环境常规导航、关闭页面、最小化时使用 `EmptyWorkingSet`、`SetProcessWorkingSetSize(-1,-1)` 或等价人为工作集裁剪来美化数字。** 它们不能消除仍然被引用的对象，可能增加缺页和访问延迟。不要加入强制全量 GC 等补救方案；C++/WinRT 本身也不使用托管 GC。诊断实验如需裁剪工作集，必须与正式结果分开报告。

Segment Heap 仅在 B 的 Settings exe manifest 中做开关 A/B，保持其他条件相同，测试原生堆内存、碎片、启动、交互延迟与兼容性。支持 Windows 10 2004 / build 19041 起的 manifest 声明；实际支持范围以部署测试为准。合并到现有 manifest，不覆盖其他设置：

```xml
<application xmlns="urn:schemas-microsoft-com:asm.v3">
  <windowsSettings>
    <heapType xmlns="http://schemas.microsoft.com/SMI/2020/WindowsSettings">SegmentHeap</heapType>
  </windowsSettings>
</application>
```

Segment Heap 可能降低原生堆碎片和管理开销，不会修复引用泄漏、XAML 对象持有或 GPU 资源泄漏。不得无测量地修改 Core 的堆策略。若收益不明确或发生回归，保留默认堆。

### 6.3 页面及资源管理

- Navigation Shell 唯一；页面首次访问才创建；简单页面可在本次会话内有限复用，限制实例数和总缓存，不允许导航历史无限增长。
- 重型页面失活时停止 Timer、预览、事件订阅、异步请求；必要时释放页面对象和图像。离开页与销毁页的语义明确区分，重复激活不得重复订阅。
- 使用 RAII、事件 revoker、明确的 `event_token` 撤销及 `weak_ref` 等适用机制；检查捕获强引用的 lambda、长生命周期服务与 ViewModel、异步 continuation、页面互相引用。
- UI 线程不执行磁盘扫描、安装、网络、同步 IPC、大图解码；后台任务支持取消，回到 UI 线程前检查页面/会话有效性。
- 合理使用 `x:Bind`、`x:Load`（适用且支持的场景）、轻量控件模板、虚拟化列表；避免在破坏虚拟化的容器中嵌套长列表。减少无必要绑定、布局层级、刷新和全局单例。
- 插件列表、预览与图标按需生成；限制尺寸、并发和缓存。不得加载实际插件 DLL/模型来渲染设置。
- 静止时不持续渲染动画或轮询，DispatcherQueue 不得积压无界任务。关闭时撤销订阅、取消任务、释放资源并真正退出；进程退出是最终隔离保障，不是忽视会话内泄漏的理由。
- 设置进程可以临时占用较多内存，但打开期间仍需流畅、稳定且增长有界；不得自动重启来隐藏泄漏。

## 7. Settings 视觉与交互设计

目标：现代、克制、原生 Windows 风格，而非简单替换 TabControl 或堆砌装饰。建立共享 Design Tokens 和可复用组件（颜色、字体、间距、圆角、图标、焦点、控件状态）。

建议布局为侧边导航 + 内容区；页面根据现有功能映射 General、Capture、Monitor、Pin、Hotkeys、Appearance、Plugins、About/Updates（不要求新造不存在的功能）。采用 Settings Card、清晰分组、说明文字、状态/错误反馈、主题跟随系统及可选深浅色；插件管理突出 Installed / Enabled / Loaded / Active 的实际含义，不能将这些状态混为一谈。搜索、复杂预览等按需求和优先级逐步实现。

| 效果 | 策略 |
|---|---|
| 圆角、间距、排版、矢量图标 | 优先，统一规范 |
| Hover、短时过渡 | 适量，建议 150–200 ms，不阻塞交互 |
| Mica | 可采用系统支持的效果，提供无效果回退 |
| Acrylic | 局部使用且实测，尊重系统透明度设置 |
| 个性化预览 | 在对应页面按需创建，离开停止/释放 |
| 全局实时模糊、永久动态背景 | 不采用 |

必须考虑 DPI、窗口缩放、多语言/长文本、键盘导航、焦点可见、屏幕阅读器/Automation、对比度、系统高对比与减少动画偏好。没有 GPU 视觉效果也必须完整可用。不要为了视觉表现损害热键录入、错误反馈、设置保存一致性或降低系统兼容性。

## 8. 插件设置 schema（后续增量）

将常见插件设置从具体 UI 框架解耦：插件包提供静态、可版本化的声明式 schema，Core 提供元数据和配置，Settings 根据 schema 渲染；优先复用现有 manifest / 配置契约。用户仅查看未加载插件的设置，不应加载该插件。

```json
{
  "schemaVersion": 1,
  "plugin": "nskry.example",
  "settings": [
    {"key":"language","type":"select","label":"Recognition language","options":["auto","en","zh"],"default":"auto"},
    {"key":"enabledOption","type":"boolean","default":false}
  ]
}
```

示例为假设字段，不表示现有 OCR 插件拥有这些选项。初期支持 boolean、number/range、string、enum/select 等必要类型，明确默认值、校验、国际化、依赖/可见性、敏感字段、未知版本/字段兼容和大小上限。Core 校验并保存，UI 不信任第三方 schema；禁止 schema 执行任意代码。复杂自定义界面属于后续独立设计，不默认加载第三方 DLL 进入 Settings 或 Core，仅在有明确隔离和生命周期契约时考虑。

保留现有插件 ABI 和 Installed != Loaded 原则；不因新设置前端要求用户安装无关业务插件。Schema 改造不是 PoC 阶段的阻塞条件，先用真实可用的元数据接口验证。

## 9. PoC：仅 A 与 B 两组

| 组 | 实现 | 目的 |
|---|---|---|
| A | 当前 Win32 Settings（原版、现有构建） | 真实性能基线、功能和兼容性基准 |
| B | 独立 Settings exe，WinUI 3 + C++/WinRT | 验证架构隔离、现代 UI、内存与流畅度 |

B 包含 B0（默认 Heap）与 B1（Segment Heap），只是组内单变量实验，不增加框架对照组。禁止开发 C#、WPF、Qt、WebView2 等 PoC。为减少混杂因素，保留原版 A 的测量结果；同时可在相同 Core 服务迁移后重测 A（仍属于 A 组），明确区分原版与解耦后的基线。若需要解释进程隔离与 UI 框架各自的成本，可记录 A/B 不同生命周期及单次操作时间，不要求额外实现另一套 Win32 独立前端。不能据此将所有 A/B 差异直接归因于 WinUI 框架。

PoC 必须包含四个代表性页面：General、Appearance、Hotkeys、Plugins。要求真实配置读取/应用、真实热键校验、插件元数据读取、导航、深浅色及预览生命周期，不能仅做空白控件 demo。PoC 的插件压力测试允许模拟大量元数据，但必须与真实操作测试分开。Settings 不依赖原生插件加载。使用真实 IPC 和实际启动/退出机制。

### 9.1 测试方法

- 使用 Release x64、无调试器、固定 SDK/构建参数、同一设备与电源/显示/GPU 配置；按现有兼容范围覆盖代表性 Windows 版本。记录 CPU/GPU/RAM、驱动、系统 build、刷新率、后台负载和应用 commit；在条件允许时覆盖低配置、iGPU 与 dGPU。未获得的设备明确列为未测试，不得编造。
- 分别记录冷启动（定义缓存/重启条件）与关闭进程后的热启动（OS 文件缓存可能存在，不保活 UI）。至少重复 30 次用于初步 P95，条件允许增加样本，并记录中位数/P95/最大值及异常。A 若已驻留 Core 中，应记录其前置成本，不能将其称作独立进程冷启动。
- 所有内存数据分别报告 Core 与 Settings/相关子进程的 Private Bytes、Private Working Set、必要的共享内存/系统 commit、GPU dedicated/shared memory；注意不可将共享内存重复相加。分别记录启动前、首次交互、页面预热后、压力测试过程、关闭及稳定后。记录线程、Handle、GDI/USER 对象及可获得的页面实例数量。
- 以点击至真实可交互（首屏控件可用、配置已就绪）为启动口径；页面切换测到首个可交互完成，不以窗口显示即算成功。帧时间、输入延迟与实际显示刷新率分开记录。对测量自身引入的开销作说明。
- 对比时保持核心功能、场景和工作负载一致；B0/B1 唯一差异为 heap manifest；相同场景重复并交替执行。先预热固定页面集再观察增长曲线；记录峰值、平台和斜率，不能凭一次采样或工作集下降认定没有泄漏。

### 9.2 测试清单

| 测试 | 场景 / 次数 |
|---|---|
| Idle Baseline | Core 未打开设置、无活动功能，稳定采样至少 10 分钟 |
| Cold / Warm Start | 每组每类至少 30 次（条件不足说明） |
| Navigation Stress | 四页轮换 1000 次，记录实例、内存趋势和导航耗时；覆盖用户实际速度及压力速度 |
| Open / Close | 100 个完整打开关闭周期，B 每次确认对应进程真正退出 |
| Long Session | Settings 连续打开 2 小时，覆盖静置与周期性交互 |
| Theme Stress | 深浅色切换 100 次，检查渲染、资源释放及系统主题跟随 |
| Plugin Stress | 正常数量与大量模拟元数据；记录数量并验证虚拟化、滚动、搜索（若有）、无 DLL 加载 |
| Appearance Stress | 反复进入/离开预览、缩放、DPI/主题变化，检查缓存和 GPU 资源 |
| Hotkey / Config | 无效值、冲突、保存失败、断线重连、版本不匹配、重复请求和重启后持久化 |
| Crash Isolation | 仅测试环境模拟 Settings 崩溃、Core 退出、IPC 断开、退出超时及重复打开 |
| Concurrent Usage | 游戏/动态监控/多 Pin 同时运行，比较打开/关闭 Settings 前后的延迟、帧时间、CPU/GPU |
| Deployment | 干净系统安装、Runtime 缺失/版本不符、无网络场景（若支持）、升级、卸载和回退 |
| Native Regression | 按第 4/5 节对现有捕获、PiP、Pin、标注、保存、热键逐项回归 |

推荐工具：WPR/WPA（ETW、CPU sampling、UI thread、heap allocation）、VMMap（内存类型）、Process Explorer（进程资源/模块）、GPUView、PresentMon、PIX 或其他适合 D3D11 的工具。必要时使用 UMDH/WinDbg/原生引用诊断；不为 C++/WinRT 增加 .NET GC 工具链。Release 测试与附加诊断器的追踪结果区分报告。

## 10. 初始性能预算与验收门槛

这些数字是产品建议的初始目标，不是当前项目或 WinUI 3 的已知实测数据。对不合理目标可以提交基线、原因、替代目标及影响供产品方确认，不得自行降低门槛。资源释放与依赖隔离属于硬性架构要求，不能因视觉效果而豁免。

| 维度 | 初始目标 / 门槛 |
|---|---|
| Core 空闲 CPU | 长时间平均接近 0%，相对原版无显著回归；报告采样窗口与 CPU 口径 |
| Core 空闲 GPU | 无 Nskry 主动持续渲染，不初始化 Settings GPU/Runtime |
| Core 未打开设置时 | Settings 进程不存在、WinUI Runtime 初始化次数 0；Core 无 WinUI/XAML 依赖 |
| B 首次可交互 | 冷启动 P95 ≤ 1.5 s；热启动 P95 ≤ 800 ms |
| B 缓存页切换 | P95 ≤ 100 ms；首次创建的页面另外报告 |
| B 动画/交互 | 60 Hz 设备以稳定 60 FPS 为目标，检查卡顿帧和输入延迟；尊重系统减少动画 |
| B 额外私有提交内存 | ≤100 MiB 理想；100–150 MiB 可接受；150–200 MiB 必须深入分析并请求确认；>200 MiB 超出初始预算 |
| B 会话内增长 | 固定页面集预热后应进入有界平台；不得出现持续无解释的对象或私有提交增长；同步查看 GPU/handles |
| B 关闭后 | 进程及其专属关联进程退出、无孤儿、该已退出进程私有内存不再存在；正常关闭建议 2 s 内退出（初始建议值） |
| Core 关闭设置后 | 同一工作负载稳定基线下 Private Bytes 不持续增加 >5 MiB；100 次无累积趋势 |
| Crash isolation | Settings 崩溃/退出不导致 Core 崩溃，不中断截图、监控、钉图、热键 |
| 静态 Pin | 无主动周期性整图渲染，关闭后资源释放 |
| PiP 隐藏 | 停止 Present；无其他消费者时尽可能暂停上游捕获链 |
| PiP 活跃 | 达到所配置的帧率（源与硬件可满足时）；无无界队列；捕获和显示延迟无明显回归 |
| 竞态/并发 | Core 消息循环不等待 UI，Settings 使用期间不产生不可接受的捕获/游戏掉帧或响应回归 |
| 安装部署 | 不破坏既有安装/升级、系统支持及插件行为；记录额外安装体积及 Runtime 依赖 |

对会话内泄漏、并发回归等没有固定数字的门槛，先根据 A 组重复测量的噪声和用户实际场景明确可复现的阈值（例如 p95 帧时间、掉帧比例、最后几轮内存斜率），提交在报告中，不能事后挑选有利标准。关闭后 OS 文件缓存、DWM 或共享 Runtime 资源不保证立即归零，因此不要宣称全系统 RAM 恢复到逐字节相同；验证的是进程隔离、专属资源回收和 Core 无持续增量。

### 10.1 WinUI 3 正式采用决策

- **PASS**：硬性架构及功能门槛全部通过；启动、流畅度、内存和并发指标达到认可的预算，且视觉与可用性有明确改善。Segment Heap 只在 B1 相比 B0 有可验证收益、无显著回归时采用。
- **CONDITIONAL / BLOCKED**：环境不足、结果不稳定、内存 150–200 MiB、兼容性不明或局部性能问题。保留 Win32 正式前端；列出阻塞、复现与下一步，等待产品方确认，不宣称已通过。
- **FAIL**：持续泄漏、Core 依赖污染、资源无法回收、明显卡顿、核心功能回归、不可接受部署/兼容问题。修复再测；如果 WinUI 3 仍不合格，保留解耦后的架构和原生回退，停止全面迁移。其他框架选型另行决定，不在此次任务自动扩展。

## 11. 分阶段实施顺序与交付

按可独立审查和回退的小批次实现，避免将性能优化、IPC 重构和视觉重写混在一个不可定位回归的大提交中。

| 阶段 | 工作 | 交付 / 阶段门槛 |
|---|---|---|
| 0 | 现状审计、构建与性能基线 | 记录 commit、现有模块/路径、功能清单、依赖图、A 组原始基线；不可测项说明 |
| 1 | 原生 PiP/Pin 性能候选验证与优化 | Trace 证据、最小修改、前后对比、资源生命周期/功能回归测试 |
| 2 | Settings 业务解耦、IPC contract 与生命周期 | 保留原 Win32 可用性；配置单一权威、异步 IPC、权限及错误、崩溃/退出测试；Core 无 UI 框架依赖 |
| 3 | WinUI 3 C++/WinRT 四页 PoC | B0/B1、真实 IPC、基本 design system、启动/关闭测试、可重复构建 |
| 4 | A/B Benchmark 和决策 | 按第 9/10 节提交原始数据和 PASS/CONDITIONAL/FAIL 结论；不达标不迁移 |
| 5 | 正式 Settings 迁移（通过阶段 4 且获准后） | 迁移剩余页面、现有功能与配置完整兼容、DPI/主题/可访问性、部署和回退 |
| 6 | 插件声明式 schema 与长期回归 | 逐步接入官方插件；不加载未使用插件；第三方协议、兼容策略及持续性能验证 |

阶段 1 和 2 可在互不依赖的前提下并行或调整顺序，但必须先建立阶段 0 基线。阶段 3 不需要完整重写 UI；阶段 5 的全量迁移不得在阶段 4 未通过时开始。现有插件开发不因本规划停止。测试失败时优先隔离问题与最小修复，不引入无关技术栈或大型依赖。

### 11.1 建议提交给项目的材料

路径根据仓库规范调整，不强制创建重复文档：

- 架构/实施设计：当前与目标依赖图、IPC 协议和资源生命周期、配置权威、回退机制。
- `ui_performance_baseline.md`：A 组数据及环境、方法、原始日志/trace 路径。
- `ui_native_optimization_report.md`：每项候选、实际热点、前后比较、保留或回退的原因。
- `settings_winui_poc_report.md`：A/B0/B1 比较、功能验收、内存趋势、启动与帧时间、安装依赖、已知问题、推荐结论。
- 自动化测试和基准脚本：可复现参数、运行方式；将功能/协议、生命周期、泄漏趋势与性能回归纳入后续版本检查。重型性能测试可以单独执行，避免使日常 CI 过重。

### 11.2 Agent 每阶段汇报格式

```text
阶段 / Commit:
本阶段目标与实际修改:
现有功能兼容性:
构建与测试（命令、结果）:
性能指标（场景、A、B0、B1 或前后值、采样口径）:
资源生命周期验证:
已知问题 / 未测试项 / 阻塞:
偏离本文的决策与理由:
是否通过验收及下一阶段建议:
```

禁止将设计预期写为实际收益。无法在当前环境进行 Windows 真机测试时，可以完成静态审计、设计和可运行测试脚本，但明确标记 runtime 验收未完成。

## 12. 参考资料与社区反馈

以下链接用于 Agent 核对技术原理及对应问题当前状态，不能作为 Nskry 实测证据。社区反馈与版本相关，不能从单个项目归纳所有 WinUI 应用的性能。

- [用户提供的 B 站视频](https://www.bilibili.com/video/BV1ZzhK6ZETk/)：此前无法直接读取评论，关于 EmptyWorkingSet 与 Segment Heap 的说法来自用户转述。
- [OneMMC NavigationService.cs](https://github.com/LuicdLabs/OneMMC/blob/master/src/OneMMC/Services/NavigationService.cs)：此前公开代码观察到延迟后强制 GC 与工作集裁剪；本项目不采用该生产策略。作者提及 Segment Heap，不代表其正式版本已验证有效。
- [Live Photo Box](https://github.com/LengxiQwQ/live-photo-box)：富媒体软件与 Settings 管理 UI 的负载不同；用户反馈卡顿是选型风险信号，不是已经定位的框架缺陷。
- [WinUI issue #9044](https://github.com/microsoft/microsoft-ui-xaml/issues/9044)、[WinUI issue #11010](https://github.com/microsoft/microsoft-ui-xaml/issues/11010)、[CsWinRT issue #413](https://github.com/microsoft/CsWinRT/issues/413)：导航、缓存、回收与投影层问题案例；须核对实际 SDK 版本和修复状态。
- [Windows App SDK release notes](https://learn.microsoft.com/en-us/windows/apps/windows-app-sdk/release-notes/)：选择已验证的受支持稳定版本，不在本文锁死未经测试的具体版本号。
- [Application manifests / heapType](https://learn.microsoft.com/en-us/windows/win32/sbscs/application-manifests#heaptype)：Segment Heap manifest。
- [EmptyWorkingSet](https://learn.microsoft.com/en-us/windows/win32/api/psapi/nf-psapi-emptyworkingset)：工作集裁剪 API。
- [Job Objects](https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects)：进程生命周期管理。
- [Windows UI performance](https://learn.microsoft.com/en-us/windows/apps/performance/)：按实际 SDK 核对适用的 XAML 优化建议。

## 13. 最终原则与任务完成定义

本次升级的核心成果不是强制采用 WinUI 3，而是使 Nskry 拥有可测量的原生 UI 性能、与框架无关的设置业务边界以及可释放的现代 Settings 前端。用户在未打开设置时不支付该 UI Runtime 的常驻成本；打开时获得可接受资源占用下的高质量视觉与流畅体验；关闭时资源随进程释放。PiP、Pin 和截图路径继续性能优先。

**先建立基线，再优化；先隔离，再迁移；先验证，再正式采用。**
