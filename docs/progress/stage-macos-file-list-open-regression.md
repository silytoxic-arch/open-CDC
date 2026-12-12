# macOS 文件列表工程打开回归补齐

2026-12-11，基线 `64267fd`，应用版本 0.96.1，严格验收策略 289。

## 缺口与修复

`runProjectFileOpenTest` 从当前工程复制配置，再将 `sources` 替换为不存在的 HDL，以检查错误提示和恢复流程。若原工程通过 `.f` 声明源文件，配置同时保留 `fileListInputs`。序列化优先保留原始声明，因此这个反例仍读取有效源文件，等候错误结果后报测试失败。普通直接源文件工程没有暴露此缺口。

反例现在清除 `fileListInputs`，与工程编辑器替换源文件的行为一致。新增 `gui.project_file_list_open`：从 smoke 工程构造两级文件列表，执行现有完整文件打开测试，要求退出 0 且输出最终成功标记。覆盖启动事件、运行中最新请求、模态对话框排队、缺失 HDL 的完整路径与 Messages/Clock Domains 提示、恢复、损坏清单及非法字段和路径。保留原有直接源文件回归。macOS GUI 仍共用 `opencdc_desktop` 锁。

这是验证辅助代码修复，没有修改产品工程读取、序列化或 CDC 判断。不能据此声称 Desktop 原生读取等待问题的根因已修复。现有已交付的 `b9a726f` 应用包保持原样。

## 本机验证

构建和 CTest 均在 `/private/tmp/opencdc-recovery-build-bw0wq6ie` 执行，证据在 `/private/tmp/opencdc-file-list-open`。

- 修复前构建：新嵌套列表用例退出 1，报 `a missing HDL file did not surface a failed analysis and its Messages panel`。
- macOS Release 增量构建成功。
- 定向回归：`gui.project_file_open`、`gui.project_file_list_open`，2/2 通过。
- 完整 CTest：1195/1195 通过，91.962 秒；其中 182 项 GUI 检查串行占用桌面锁，监测到 GUI 峰值 1，结束残留 0。
- 同一嵌套列表反例在未改的 `b9a726f` 安装包、`QT_QPA_PLATFORM=cocoa` 下退出 1；修复后的构建使用 Cocoa 运行退出 0，0.834 秒，收到最终成功标记，GUI 峰值 1、结束残留 0。这是直接进程内文件打开事件测试，不代表新增 Launch Services 或系统权限修复。
- `git diff --check` 通过。持久化日志：`build/macos-release-43e4a50/file-list-open-regression`。

未更改前端、IR、时钟、CDC 规则或厂商模型；本轮不重复真实工程语料或生成新 DMG。其他平台暂停，未验证。未推送 GitHub。
