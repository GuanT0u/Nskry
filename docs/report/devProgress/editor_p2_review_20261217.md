# Nscry 扩展编辑器 0.3.0 代码审查

2026-12-17，Release x64 工作区。覆盖扩展编辑器 P0–P2、共用标注历史、录屏 GIF 编码接入。对照 docs/2026-12-16-0228.md 和 editor_p1_20261217.md。仅做审查与探针测试，未修改产品实现。

## 应先修复

1. **对比对象随图层顺序漂移，已复现。** src/comparison.cpp 的 Normalize 只检查索引和数量，Prepare 按当前顺序取图。src/canvas.cpp 的 Raise 和 Remove 改变顺序。导入红、蓝、绿三张图，默认对比红、蓝，选中红图置顶后仍显示 A1/B2，实际变为蓝、绿。可能导出用户未打算分享的第三张图。用稳定图层 ID 表达选择，显示时再算序号。删除已选对象后明确提示重选，避免用强引用保留已删除图片。覆盖置顶、删除前一层、删除目标、撤销、重做和 GIF 两帧解码。
2. **历史保留缺少总量限制，已复现。** src/canvas.h 的 Change 保留 Scene，图层共享 Picture。src/window.cpp 的 32 张约束只针对当前图层。五次新增独立 4K 位图再移除后，当前仍一层，私有提交增加约 158.5 MiB，GDI 对象增加 10。销毁 Canvas 后回落。建议对不同 Picture 去重计费，优先回收最旧历史，保留可理解的撤销边界，预算不足时在解码前提示。画布历史与各图层标注历史须同步裁剪。现有移动测试只反复引用两张图片，测不到该问题。
3. **双历史异常安全，代码路径确认，未注入分配失败。** src/canvas.cpp 的 History 先 swap 场景或调用标注 Undo/Redo，后向目标栈 push_back。扩容失败时旧栈仍保留已执行的操作。MarkEdited 同样在标注改变后才 Record。共用 src/ui/annotation/annotation_engine.cpp 的 AddShape 也先 push 形状、后记录历史。Window::Proc 捕获异常仅蜂鸣，编辑仍会继续。此前轻编辑器做过类似的两阶段提交修复。建议把变更预留、执行、提交收进统一文档操作，复用 ReserveHistory，失败时保证选中态、画布、双栈及旧重做分支不变。测试须覆盖扩容失败与撤销后改走新分支。

## 性能

在 build/verify 使用独立 editor-review.cpp 链接已有 Release editor_canvas.lib。两轮独立进程，每组合预热一次、计时 15 次取均值。纯色 3840 × 2160 图层叠放，缩放 0.28，目标 GDI+ Bitmap 为 1104 × 720。带取色组在 Draw 后调用一次 Magnifier::Sample。未包含屏幕呈现、工具栏、放大镜外观与窗口消息，不能换算成真实交互帧率。

| 路径 | 第一轮 | 第二轮 |
| --- | ---: | ---: |
| 单层绘制 | 125.36 ms | 126.37 ms |
| 单层绘制和取色 | 125.86 ms | 120.47 ms |
| 三层绘制 | 318.00 ms | 318.88 ms |
| 三层绘制和取色 | 316.67 ms | 317.34 ms |
| 初始私有提交 | 32.96 MiB | 32.91 MiB |
| 五次添加移除后 | 191.48 MiB | 191.43 MiB |
| 销毁画布后 | 1.26 MiB | 1.22 MiB |

- src/window.cpp 的 Move 在设计模式的标尺和取色悬停时整窗失效。Paint 每帧创建 DC、位图，Canvas::Draw 逐层缩放合成。优先缓存视口静态内容，单独画标尺、选中框、放大镜。按文档修订号、视口、单图状态和 DPI 失效，遮盖变更必须即时失效。取色继续使用导出精度。实测没有证据支持先重写 11×11 采样。复验实际窗口鼠标轨迹、P95、GDI 数量与变更后的取色。
- src/window.cpp 的 File 同步调用 Comparison::SaveGif。前轮双 4K 实测 1985 ms，期间编辑器消息线程无法正常响应。建议将编码和落盘移到插件工作线程，逐帧交接独占像素，限制在途帧，避免跨线程并发读写同一 GDI+ 位图。保留临时文件完成后替换的策略。核验取消、退出、磁盘写满与原文件保留。
- Paint 使用手动 GDI 清理，若中途字符串或容器分配抛异常，可能跳过 SelectObject 恢复、DeleteObject、DeleteDC 与 EndPaint。建议将绘制资源与 BeginPaint 配对封装进作用域对象。

## 依赖边界

保留按需启动的独立进程、共享标注引擎与原始图像。插件声明 NO_HOST_D3D，启动映射由局部对象释放，本轮没有验证托盘长时资源趋势。plugins/nskry-editor/CMakeLists.txt 直接编译另一个插件的私有 gif_encoder.cpp 并引入其 src 目录，建议将 WIC 编码及调色板抽到插件共用静态目标，录屏和编辑器各自提供尺寸和帧数约束，不链接进 Core。Window 集中了输入、文档、绘制、异步识别和导出，优先拆出文档事务、视口渲染和导出任务。

本轮复跑 NscryEditorTests 和 NskryRecordEncoderTests 均通过。未跑完整 CTest、真机交互帧率或故障注入。探针及编译命令保留在 build/verify/editor-review.cpp 和 build/verify/editor-review.cmd，属于本地构建产物。
