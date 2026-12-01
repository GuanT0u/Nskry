# Core 资源残留归因

基线应用源码 `2e98e1c`，使用同一个默认堆测试构建和隔离插件目录。完整 100 轮原始输出保存在 `build/ui-architecture/phase4-core-100-2e98e1c`。每轮保留 1／5／30 秒的时间点、Core 与设置 PID、内存、线程、累计 CPU 时间、句柄、GDI 和 USER。 [复现方法](ui_performance_execution.md)

## 第 10 轮检查点

第 1–10 轮均正常退出。第 10 轮关闭后 30 秒，Core 私有提交为 2.63 MiB，私有工作集为 2.00 MiB，有 196 个句柄及两个线程。与上一阶段同构建的冷态快照 182 个句柄相比，类型差值为 Event +2、IRTimer +2、IoCompletion +1、Key +1、Thread +1、TpWorkerFactory +1、WaitCompletionPacket +2，另有四个无法读取类型的对象。比较的是同构建的两个进程快照，不能据此逐一匹配句柄身份。

同一轮关闭后没有 Settings PID。快照未出现新增 Job 或 Process 类型。结合上一阶段开闭前后的同进程快照，当前证据支持设置专属 Job 和子进程句柄随会话释放。保留的计数中有线程池及等待设施，尚无分配栈确认私有提交的来源。

原始句柄快照为 `core-handles-post30-round-10.csv`，触发时间与 PID 见同目录的 `core-handle-checkpoints.csv`。该快照是旁路诊断，不作为时间或 CPU 统计样本。第 10 轮检查点不能代替 100 轮结论。
