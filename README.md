# Nscry

轻量级 Windows 截图、长截图与画中画监控工具，支持离线 OCR 文字识别和截图标注。

## 功能

- **智能框选截图** — QQ截图风格的窗口自动吸附 + 手动拖拽
- **框选后可调整** — 拖拽边缘/四角调整选区大小，拖拽内部移动选区
- **复制 / 保存** — 一键复制到剪贴板或保存为 PNG
- **固定截图** — 将截图钉在桌面最上层；支持拖动、缩放、复制、保存，以及二次标注
- **PiP 实时监控** — 框选任意窗口区域，生成画中画实时镜像
- **窗口缩放** — 固定截图和 PiP 窗口拖四角保持原始比例，拖四边自由缩放
- **区段切除** — 共享图片编辑器可删除整行/整列中段并拼合，支持撤销/重做；普通截图也可使用，无需长截图插件
- **监控聚焦隐藏** — 可设置聚焦源窗口时暂时隐藏监控，右键可为本窗单独开关
- **可选窗口效果** — 固定图与监控支持阴影/圆角，提供 Win11、近似 macOS 与自定义参数；默认关闭
- **长截图** — 从「设置 → 插件 → 长截图 → 插件设置」可保存默认方向和虚拟光标。点击长截图即可滚动，首滚前临时更改选项后点击「开始」。竖向可向下自动滚动，横向可向左或向右自动滚动，带实时预览和结果编辑。启用「虚拟光标」后，可把鼠标留在预览上滚动，点击预览可指定目标。
- **OCR 文字识别** — 默认使用按需启动的 PP-OCRv4 离线 CPU 引擎；保留 Windows OCR 快速选项，可查看或在图片上选择文字
- **区域录屏** — 可选独立插件，MP4/H.264（30/60fps目标）或GIF、暂停/继续、保存/复制、首尾时间轴裁剪；单屏选区、可选窗口跟随，MP4 可录指定应用或音频输出设备
- **截图标注** — 矩形、椭圆、箭头、画笔、马赛克和文字工具，支持撤销/重做
  绘制时按住 Shift 可画正方形、正圆，或将直线与箭头吸附到最近的 45° 方向。可在「设置 → 快捷键」改用 Ctrl 或 Alt。
- **系统托盘** — 后台运行，托盘右键菜单快捷操作
- **插件管理** — 插件按需加载，可在设置中管理；构建安装器时可提供长截图、OCR 和录屏可选包
- **输入自定义** — 快捷键录制/输入/删除、插件分区及快捷设置跳转；可调整框选线、切除预览和操作光标

## 快捷键

| 快捷键 | 功能 |
|--------|------|
| `Ctrl+Alt+A` | 截图 |
| `Ctrl+Alt+Q` | 退出 |
| `ESC` / 右键 | 取消当前截图或关闭当前操作 |

快捷键可在设置中调整。精确 OCR 自带中英文模型，任务结束后识别进程退出；快速 OCR 使用 Windows 已安装的语言组件。长截图和 OCR 插件可在设置的插件页面启用或管理。

## 构建

```powershell
# 需要 x64 Visual Studio (MSVC) + CMake + Ninja；准备依赖需要 Python 3.11+
python tools/prepare_ocr_dependencies.py
$vcvars = "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
cmd /c "`"$vcvars`" > nul 2>&1 && cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build"
```

依赖仅下载到 `build/ocr-deps/`，并校验固定 SHA-256；运行时不需要 Python、网络或 GPU。
只构建 Windows OCR 可传入 `-DNSKRY_OCR_MODEL_ENGINE=OFF`，不需要上述依赖准备。
完整 OCR 插件包必须包含 `engine/`，不能仅复制 DLL。安装与资源限制见 [OCR 插件说明](plugins/nskry-ocr/README.md)。

如需构建安装器，先完成上述 CMake 构建。构建过程会生成官方插件包：
`installer/bundled/nskry-scroll.nskryplugin` 和
`installer/bundled/nskry-ocr.nskryplugin`、`installer/bundled/nskry-ocr-provider.nskryplugin`、`installer/bundled/nskry-record.nskryplugin`。再运行 Inno Setup：

```powershell
iscc installer/NskrySetup.iss
```

安装器会显示当前 `installer/bundled/` 中实际存在的官方插件作为可选组件，并通过 Nscry 自己的插件安装流程完成校验和安装。
翻译已有[中英离线开发 MVP](plugins/nskry-translate/README.md)，需单独准备运行时/语言包，尚未通过正式发行门禁，不随安装器发布；在线引擎尚未实现。
配套新版 Core、OCR 0.6.3 与翻译 0.2.0 支持 OCR 结果页一键交接翻译，以及框选后自动判断中英方向并翻译；语言包可复用。
录屏需要同轮构建的 Core，范围、资源实测及待验收限制见 [录屏说明](plugins/nskry-record/README.md)。

## 技术栈

C++20 · Win32 API · D3D11 · Windows.Graphics.Capture · Windows OCR · ONNX Runtime CPU · GDI+

## 文档

- [桌面 UI 设计规范与实施计划](docs/Proposal/desktop_ui_design.md) — 宿主与官方插件的视觉、交互、中英双语和验收规则
- [静态网站工程](website/README.md) — 本地构建、教程与插件目录内容维护、部署边界
- [参与开发与 PR 规范](CONTRIBUTING.md) — 贡献流程、代码边界、测试/性能证据和审核要求
- [项目交接文档](docs/HANDOFF.md) — 完整架构、决策、构建说明
- [插件 SDK](sdk/nskry_plugin.h) — 插件开发接口
- [基础能力与插件边界](docs/architecture/core_plugin_contract.md) — Core/可选插件归属、共享编辑器与动作入口
- [插件开发规范](docs/plugins/development_standard.md) — 官方/第三方交付、依赖、生命周期与测试门禁
- [第三方插件政策](docs/plugins/third_party_policy.md) — 身份、权限、责任与更新说明
- [GPL 发行与防冒充规划](docs/governance/distribution_and_brand_protection.md) — 合规、签名、品牌及举报路线
- [前置插件与图片区段删除规划](docs/Proposal/plugin_prerequisites_and_image_splice.md) — 允许独立前置、通用编辑功能边界
- [独立开源插件许可例外](PLUGIN_EXCEPTION) — 自定义附加许可；[范围及授权记录](docs/governance/plugin_license_exception.md)
- [安装器构建说明](installer/README.md) — per-user Setup 与可选官方插件打包
- [插件与发行计划](docs/nskry_distribution_plugin_plan.md) — 插件生命周期、包格式和发行规划

## License

Nscry is licensed under the GNU General Public License, version 3 or later
(GPL-3.0-or-later). See [LICENSE](LICENSE) for the notice and [COPYING](COPYING)
for the full license. The Covered Host additionally carries the custom
[Nscry Independent Open-Source Plugin Exception 1.0](PLUGIN_EXCEPTION).
GPL permits compliant paid redistribution; it does not
grant official certification or imply Nscry endorsement.

允许合规地销售 fork、收费分发及提供安装服务；请明确
[Nscry 原项目来源](https://github.com/GuanT0u/Nskry)，保留适用版权/许可声明，区分第三方服务与官方。
独立开源插件可以自行选择开源许可证，通过公开 SDK 结合宿主无需仅因结合而改用 GPL。
例外不覆盖闭源插件、不改变 Core 修改和第三方依赖许可，也不追溯适用于未附例外的旧发行物。
