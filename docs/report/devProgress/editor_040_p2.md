# 扩展编辑器 0.4.0 P2 验收

插件版本 0.4.2。使用说明见 [README](../../../plugins/nskry-editor/README.md)。

## 实现与边界

固定与名称使用独立 DPAPI 加密的 .label 文件。保留 P1 的 .recent 格式，修改名称不写回工程。按时间排序的存储列表与固定优先的界面顺序分开，恢复上次编辑仍按最后保存时间选择。固定记录占用容量，配置缩减不得挤掉固定项。清空全部及退出清空包括固定记录。

多选仅向独立编辑器传递布局和记录标识。recent_composition 依次读取工程，复用画布绘制将每条完整成图渲染到对应图层，再调用 Scene::Arrange 和 Comparison。每次只保留一个源工程和已合成的图层。原记录内部标注可通过原工程继续编辑。组合失败不发布部分结果。

## Release x64

- 隔离桌面实际安装包从 0.4.1 升至 0.4.2，启动、热键恢复、自动保存、改名、固定、横拼、纵拼、对比、单窗口不记录、退出清空通过。通过窗口消息操作，未实测物理键鼠。
- 相关 CTest 6/6 通过。包括固定过期记录、改名保持时间戳、固定项容量不足拒绝新写入、同一记录更新、拒绝缩减至固定项以下、取消固定、删除和清空、遮盖像素、A/B 身份、缺失和重复记录。
- build/editor-042-check2 目录包含 recent-list.png、recent-multiple.png、recent-row.png、recent-column.png、recent-compare.png。
- build/ui-preview-editor-042 为独立试用目录。实装插件 DLL、编辑器 EXE、manifest 与构建产物哈希一致。Core 与 P1 的 SHA-256 相同。本轮未单独做大图耗时或峰值内存对照。

插件包 SHA-256 为 E65E785A3344EAF8730ACAB39247A565FE90D50FFB30E2F75B3FE7FCBE33DF08。
