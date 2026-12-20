# 长截图与图片编辑器复测与优化报告 · 2026-12-16

承接 [editor_review_20261215.md](editor_review_20261215.md)（基于 HEAD `dbad85b` 的本地未提交工作区）。修改代码前已将当前工作区构建冻结为独立对照程序 `D:\codes\Nskry\build\baseline-20261215\NskryPerfBaseline.exe`（及最初未加扩展探针的 `NskryHostPluginUiTests_baseline.exe`），随后在同一机器负载窗口交替运行修改前后程序，原始逐轮数据保存在 [editor_ab_20261216.csv](editor_ab_20261216.csv)。

---

## 1. 切除与历史操作复测及优化（含 P95 波动核实）

### 1.1 切过笔迹 P95 回退核实
- 在修改任何生产代码前，对独立对照程序连续运行 10 轮（整机 CPU 0%–62.7%）：
  - `shift`：中位数 `0.410 ms`（范围 `0.405–0.418 ms`），P95 中位数 **`0.455 ms`**（范围 `0.436–0.518 ms`），128 步历史 `22.23 ms`。
  - `cross`：中位数 `0.557 ms`（范围 `0.546–0.594 ms`），P95 中位数 **`0.642 ms`**（范围 `0.589–0.725 ms`），128 步历史 `19.94 ms`。
- 结论：交接文档中 `cross` 最终版 P95 `2.943 ms`（`1.07–4.31 ms`，同轮 `shift` 亦出现过 `4.412 ms` / 历史 `110.1 ms`）属于机器调度负载波动，并非算法较旧版基线（`1.972 ms`）发生真实回退。

### 1.2 证实的可重复热点与改进
1. **画笔包围盒重复遍历**（`src/ui/annotation/annotation_shape.h`、`src/ui/editor_strip.h`）：原 `PenShape::Bounds()` 每次均全量扫描全部采样点，单次切除对同一条 2048 点笔迹最多扫描 3 遍。现为 `PenShape` 维护增量包围盒缓存；利用 `Collapse` 单调非减性质在正向切除与无切口平移撤销时 `O(1)` 更新包围盒，仅在含切口还原点撤销时标记延迟重算，保持点循环无跨迭代依赖以便向量化。
2. **切口样本结构与纯平移零克隆**（`src/ui/editor_strip.h`）：
   - `EditorStrip::Sample` 索引改为 `uint32_t`（单点 16 B 降至 8 B）。
   - 位于切口之后（`lo >= m_last`）的 `BoundedAnnotation` 与 `TextShape` 只做可逆坐标加减平移，不再调用 `Clone()` 复制对象与 `std::wstring`（保留缩放比例与反向箭头端点方向）。仅跨切口（`lo < m_last && hi > m_first`）的非画笔形状保留 `Clone()` 副本。
3. **批量删除图形 `O(N)` 压缩与逆向归并**（`src/ui/editor_strip.h`）：宽切口一次删除多个图形时，正向执行以 `std::erase_if` 单趟线性压缩代替逐个 `vector::erase`；撤销执行预留容量后自右向左单趟归并还原至原索引，消除 `O(K·N)` 容器搬移。
4. **冷态文字测量复用兼容内存 DC**（`src/ui/annotation/annotation_shape.h`）：`TextShape::NaturalExtent()` 使用线程局部 `1×1` 纯 GDI 内存 DC（不持有跨 `GdiplusShutdown` 生命周期的静态 GDI+ 对象），避免首次批量测量时反复锁定屏幕 `GetDC(nullptr)`。

### 1.3 五轮交替 A/B 实测（3840 × 2160 画布，各列取 5 轮中位数）

| 负载 | 说明 | 版本 | 中位 CPU | 额外私有提交 MiB | 单次切除中位 ms | 单次切除 P95 ms（5 轮波动范围） | 历史总耗时 ms |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| `shift` | 64×2048 点画笔 + 64 矩形，64 次 4px 整体平移 | 修改前 | 82.0% | 0.883 | 0.367 | 0.596 (`0.574–0.816`) | 20.284 |
| `shift` | 同上 | **修改后** | 73.1% | **0.574** (-35%) | **0.233** (-37%) | **0.393** (`0.294–0.442`, -34%) | 23.015 |
| `cross` | 64×2048 点画笔 + 64 矩形，64 次 4px 切过笔迹 | 修改前 | 72.1% | 1.363 | 0.558 | 0.863 (`0.855–1.098`) | 18.336 |
| `cross` | 同上 | **修改后** | 72.6% | **0.879** (-36%) | **0.334** (-40%) | **0.527** (`0.485–0.639`, -39%) | 17.508 |
| `wide` | 64×2048 点画笔 + 256 切口内小矩形，16 次 64px 宽切口（32 步历史） | 修改前 | 76.9% | 2.391 | 0.781 | 1.425 (`1.066–2.842`) | 5.184 |
| `wide` | 同上 | **修改后** | 78.0% | **1.125** (-53%) | **0.468** (-40%) | **0.974** (`0.799–1.104`, -32%) | 5.280 |
| `varied` | 64×2048 点画笔 + 64 矩形，64 个不同纵坐标各切 8px | 修改前 | 68.3% | 1.789 | 0.509 | 0.882 (`0.824–0.933`) | 13.112 |
| `varied` | 同上 | **修改后** | 73.8% | **1.078** (-40%) | **0.302** (-41%) | **0.556** (`0.471–0.592`, -37%) | 13.865 |
| `text` | 256 段文字 + 16×1024 点画笔，64 次 8px 跨区切除 | 修改前 | 69.3% | 4.168 | 0.111（首切 `124.1 ms`） | 0.278 (`0.230–0.334`) | 1.935 |
| `text` | 同上 | **修改后** | 73.3% | **2.266** (-46%) | **0.073**（首切 `70.9 ms`, -43%） | **0.170** (`0.099–0.296`, -39%) | 2.479 |

---

## 2. 用户可感知的界面与导出耗时（`LongImageCropWindow`）

测试画布：`3840 × 4320` 长图 DDB，`960 × 650` 窗口，含 32 条 1024 点画笔（8 条带阴影）、64 段文字、32 个矩形/箭头、5 块跨切口马赛克（4 块 `600×400` 块大小 12 + 1 块 `600×400` 块大小 6，合计约 13,500 个马赛克块），连续执行 10 次横切 + 10 次纵切形成 **11 × 11 = 121 个碎片**。同一机器负载（CPU `30.8%–38.5%`）下按 `修改后 → 修改前 → 修改后` 交替实测：

### 2.1 证实的热点与改进
1. **马赛克逐块 `GetPixel` 与逐块 `FillRectangle`**（`src/ui/annotation/annotation_shape.h`）：原实现每帧执行约 13,500 次内核 `::GetPixel` 与 13,500 次 `Gdiplus::SolidBrush` + `FillRectangle`，导致单帧重绘高达 `600–1,120 ms`。现先与 `g.GetVisibleClipBounds` 求交裁剪可见块行列范围（视口外直接跳过），再按去重后的源扫描行 `BitBlt` 到单行 32bpp `DIBSection` 采样（兼容自顶向下/自底向上 `DIBSection` 与 DDB，与 `GetPixel` 像素严格一致），最后以 `visCols × visRows` 贴图配 `InterpolationModeNearestNeighbor` + `PixelOffsetModeHalf` 单次 `DrawImage` 完成绘制。
2. **视口外标注剔除**（`src/ui/annotation/annotation_engine.cpp`）：`AnnotationEngine::Draw` 读取当前 `VisibleClipBounds`，结合各形状 `InkMargin()`（含箭头翼展与阴影偏移）剔除完全位于可见区或局部导出区之外的已提交图形。
3. **高倍率缩放分片 `HALFTONE StretchBlt` 裁剪**（`src/ui/long_image_crop_window.cpp`）：`DrawMappedImage` 将 `GetClipBox` 提到循环外，并反推当前可见剪裁区对应的源坐标子区间（保留 2px 源像素边距）再查询 `Pieces`，既保持可见切口接缝坐标零偏移，又避免对延伸到屏幕外数千像素的大分片做整块 `HALFTONE StretchBlt`。
4. **切除模式切换避免全量子类化重置**（`src/ui/long_image_crop_window.cpp`）：`SetCutMode` 仅更新发生变化的行列切除按钮文本与提示，避免每次确认切除或切换工具都调用 `m_tooltip.Reset()` 拆除并重装 40+ 个子控件子类钩子；`LayoutControls` 仅在可见性实际变化时调用 `ShowWindow`。

### 2.2 交替实测结果对比（`AFTER 1` / `AFTER 2` 均值 vs 中间夹测 `BEFORE 1`）

| 阶段 / 场景 | 修改前中位 ms | 修改前 P95 ms | 修改后中位 ms | 修改后 P95 ms | 加速比（中位） |
| --- | ---: | ---: | ---: | ---: | ---: |
| `ConfirmCut`（仅命令与控件布局，20 次至 121 碎片） | 12.418 | 70.530 | **7.345** | **63.205** | 1.69× |
| `ConfirmCut` 后首帧 `Paint` | 619.235 | 776.727 | **76.210** | **126.455** | **8.13×** |
| `ConfirmCut + Paint` 用户总感知 | 631.957 | 791.154 | **86.310** | **164.187** | **7.32×** |
| `Paint`（1× 全览，121 碎片 + 跨切口马赛克 + 全部标注） | 898.905 | 1268.139 | **75.719** | **93.727** | **11.87×** |
| `ZoomAt + Paint`（1× ↔ 12× 连续 30 步滚轮缩放） | 486.452 | 896.250 | **51.050** | **75.641** | **9.53×** |
| `Pan + Paint`（12× 拖动，视口内含细马赛克与密集笔迹） | 228.379 | 321.746 | **28.391** | **37.407** | **8.04×** |
| `Pan + Paint`（12× 拖动，标注与马赛克均在视口外） | 50.536 | 60.384 | **4.129** | **7.865** | **12.24×** |
| `History`（仅命令与同步，20 撤销 + 20 重做，总计） | 0.833 (总 `47.74 ms`) | 4.197 | **0.875** (总 `49.10 ms`) | **3.355** | 持平 |
| `History + Paint` 单步撤销/重做用户总感知 | 592.205 | 764.754 | **71.169** | **111.002** | **8.32×** |
| `CreateRegionBitmap`（`480×320` 局部插件/OCR 选区导出） | 40.193 | 45.715 | **0.233** | **0.498** | **172.5×** |
| `CreateCroppedBitmap`（`3720×4200` 全图 121 碎片导出） | 488.445 | 586.130 | **104.046** | **131.728** | **4.69×** |

- **内存报告**：
  - 进程启动基线私有提交 `1.97 MiB`，创建窗口与标注后 `3.25 MiB`；全流程操作期间观测到的编辑状态+导出峰值私有提交 **`9.01–9.04 MiB`**（修改前 `9.01 MiB`），释放导出位图后保留 `8.96–9.04 MiB`，关闭编辑器窗口后保留 `8.01–8.15 MiB`（修改前 `8.04 MiB`）。注：测试进程启动时合成 `3840×4320` 源图临时像素数组瞬时提交峰值为 `65.42 MiB`（修改前后一致）。

---

## 3. 长截图采样与预览复核（`nskry-scroll`）

### 3.1 证实的热点与改进
1. **竖向长图 `PaintPanel` 预览随拼接长度线性恶化**（`plugins/nskry-scroll/src/scroll_sampler.h`、`nskry_scroll.cpp`）：原横向模式已先采样到小尺寸 `m_previewPixels` 再 `1:1` 绘制，而竖向模式每步都将完整拼接大图直接送入 GDI `HALFTONE StretchDIBits`，拼接 20 步（`1280×4560`）时单次预览耗时达 `11.6–55.4 ms`（高负载下最高 `82.7 ms`）。现竖向缩略预览同样直接下采样至已预分配的 `m_previewPixels` 缓冲区，单次预览稳定降至 **`0.36–0.97 ms`**。
2. **90ms 定时器采样缓冲与 GDI 表面复用**（`plugins/nskry-scroll/src/scroll_sampler.h`）：`ScrollFrameSampler` 复用屏幕捕获内存 DC/位图与帧像素容量（通过 `RecycleGuard` 在静止帧丢弃、更新 `m_last`/`m_probe` 及回退原位置时回收旧 `vector` 容量，不增加常驻帧数量），消除每 90ms 一次的 `4.7–9.4 MiB` `VirtualAlloc`/清零缺页抖动。
3. **`SameFrame` 单趟比较**（`plugins/nskry-scroll/src/scroll_stitch.h`）：合并为单趟 `((a ^ b) & 0xffffffu)` 比较，避免首像素或 Alpha 字节差异时二次扫描。

### 3.2 三轮交替实测中位数（`1280 × 960` 视口，CPU `40.4%–74.5%`）

| 场景 / 阶段 | 方向 | 修改前 ms | 修改后 ms | 说明 |
| --- | --- | ---: | ---: | --- |
| `ReadBitmap`（`1280×960` 读取） | 通用 | 2.642 (P95 `4.199`) | **0.469** (P95 `2.982`) | 复用帧容量消除页分配与零填充 |
| `BeginCapture` → 立即导出 `MakeBitmap` | 竖向 | `8.518` / 导出 `1.512` | **`4.812`** / 导出 `1.092` | 首帧预览 `4.92 → 0.48 ms` |
| `BeginCapture` → 立即导出 `MakeBitmap` | 横向 | `11.213` (转置 `4.393`) / 导出 `3.533` | `12.244` (转置 `4.219`) / 导出 `3.730` | 首帧冷分配与最终导出全图转置持平 |
| **静止采样**（每 90ms Tick 总耗时） | 竖向 | 3.961 (`Read 2.91 + Cmp 0.93`) | **1.551** (`Read 0.83 + Cmp 0.63`) | 空闲 CPU 开销降低 **61%** |
| **静止采样**（每 90ms Tick 总耗时） | 横向 | 8.756 (`Read 3.15 + Orient 4.13 + Cmp 1.26`) | **5.688** (`Read 1.98 + Orient 2.48 + Cmp 1.09`) | 空闲 CPU 开销降低 **35%** |
| **连续滚动 20 步**（单步总耗时中位 / P95） | 竖向 | 29.941 / P95 `42.495`（预览末帧 `14.41–55.43`） | **14.606** / P95 **`32.305`**（预览末帧 **`0.64`**） | 竖向预览提速 **15×–80×**，远低于 90ms 采样周期 |
| **连续滚动 20 步**（单步总耗时中位 / P95） | 横向 | 24.305 / P95 `29.363`（转置 `4.07`） | **28.140** / P95 `51.964`（转置 **`2.27`**） | 转置降至 `1.77–2.51 ms`；第 3 轮受后台 CPU 峰值抖动 |
| **对齐失败 → 静止重试 → 回到原位置** | 竖向 | 失败 `33.49` / 重试 `35.50` / **回原位 `5.36`** | 失败 `36.91` / 重试 `36.43` / **回原位 `2.66`** | 回原位立即回收 `m_probe` 并恢复状态 |
| **对齐失败 → 静止重试 → 回到原位置** | 横向 | 失败 `46.19` / 重试 `47.40` / **回原位 `7.09`** | 失败 `52.87` / 重试 `50.48` / **回原位 `4.63`** | 保持桥接与静止重试语义不变 |

---

## 4. 模块边界、异常一致性与回归验证

### 4.1 模块职责与失败/OOM 一致性修复
- **职责边界保持清晰**：`LongImageCropWindow` 仅处理交互与 GDI 绘制；几何、命中、包围盒与视口裁剪位于 `AnnotationShape` / `AnnotationEngine`；切口几何折叠与样本还原位于 `EditorStrip`；图像区段与标注历史同步位于 `EditorAnnotations`；`nskry-scroll` 仅通过公开 `nskry_plugin.h` 回调与宿主通信。
- **修复的两处状态不一致隐患**：
  1. 原 `EditorAnnotations::Cut` 先调用 `m_model.SetCrop(crop)` 与 `m_model.Cut(...)`（清空 `m_model.m_redo`），若后续 `EditorStrip` 准备阶段抛出 `std::bad_alloc`，`catch` 中调用 `m_model.Undo()` 会把**失败的切除状态**压入 `m_model.m_redo`，而 `m_engine.m_redoStack` 仍保留旧重做分支，导致两套历史失步；且非法切除前提前调用 `SetCrop` 也会污染 `m_model` 当前裁剪框。现改为**两阶段提交**：`ImageEditModel::PrepareCut`、`EditorStrip::Prepare` 与双栈 `reserve` 全部在无副作用阶段完成，任一校验失败或 `bad_alloc` 均保证 `m_model` 与 `m_engine`（含选中态与重做分支）零改动，提交阶段全部 `noexcept`。
  2. `EditorAnnotations::History`、`AnnotationEngine::ApplyHistory` 与 `LongImageCropWindow::ConfirmCut/History` 均补齐预留容量与 `std::bad_alloc` 边界保护，避免撤销恢复多图形时半途抛异常或跨 Win32 `WndProc` 栈展开。

### 4.2 定向测试结果与未测项说明
- **通过项**：
  - `NskryScrollStitchTests`：通过。
  - `NskryResourceFeatureTests`：通过。
  - `NskryPluginRuntimeTests` / `NskryPluginInputV2Tests` / `NskryPluginLegacyInputTests`：全部通过。
  - `NskryHostPluginUiTests --capture-editor-preview build\editor-preview-review`：通过并已核验深浅色预览图（`editor`/`annotation`/`draft`）。
  - `NskryHostPluginUiTests` 编辑器与标注全量断言（含新增切口边界点 `first±1, last±1`、宽切口反向批量删除顺序、切口后预缩放文字与反向箭头纯平移还原、重做分支存在时的非法切除拒绝、`Transform::Prepare` 抛 `std::bad_alloc` 时双状态一致性、跨双切口马赛克采样、混合阴影清除与单步撤销）：**全部通过**。
- **沙箱桌面限制说明（未在交互式主桌面实测项）**：
  - 当前自动化命令运行在沙箱非输入桌面（`WinSta0\exebox-*`）。Windows GDI `BitBlt(GetDC(nullptr), ..., SRCCOPY | CAPTUREBLT)` 仅读取物理活动输入桌面帧缓冲，无法跨桌面读取 `exebox` 上的测试弹窗，因此 `NskryHostPluginUiTests` 中的 `VerifyWindowBackdrop` 单项与 `NskryScrollVirtualCursorTests` 的实屏回读断言在非输入桌面下固定读到空白屏幕（与修改前基线完全一致）；此外未测实机整机功耗及占用真实鼠标键盘的物理滚轮实屏捕获。可在交互式登录桌面运行下方原始复测命令做最终实屏复核。

### 4.3 最新可启动实例路径
- 已将最新 Release 构建的 `Nscry.exe` 与 `nskry-scroll.dll` 同步更新至现有预览实例目录：
  - 启动脚本：`D:\codes\Nskry\build\ui-preview-editor-review\Start-Nscry.cmd`
  - 主程序：`D:\codes\Nskry\build\ui-preview-editor-review\Nscry.exe`
  - 长截图插件：`D:\codes\Nskry\build\ui-preview-editor-review\profile\Nskry\plugins\nskry-scroll\nskry-scroll.dll`

### 4.4 交接后复核（2026-12-16）

在活动桌面复跑 4.2 中受非输入桌面限制的两项 Release 测试。两项均通过，CTest 返回 0，总耗时 10.79 秒。

```powershell
ctest --test-dir build/verify -C Release -R "Nskry(HostPluginUi|ScrollVirtualCursor)Tests" --output-on-failure
```

| 测试 | 结果 | 耗时 |
| --- | --- | --- |
| NskryHostPluginUiTests（含 VerifyWindowBackdrop） | PASS | 7.71 秒 |
| NskryScrollVirtualCursorTests | PASS | 3.03 秒 |

预览实例的主程序、长截图插件与 build/verify 下对应产物的 SHA-256 分别一致。按 editor_ab_20261216.csv 的四种负载、每版本五轮重新计算，切除 P95 和额外私有提交的中位数均下降。shift 的 128 步历史操作总耗时中位数从 20.28 ms 上升到 23.01 ms。此前 cross 的高延迟未稳定复现，现有数据无法单独证明由调度抖动引起。

本次未复测物理滚轮实采和实机功耗。
