# macOS 原生工程打开状态与 Desktop 依赖读取定位

## 新增诊断能力

仅在显式使用 `--project-file-open-native-test <receipt>` 的验证模式下，写出原有的成功工程路径回执及伴随的 `<receipt>.status.json`。JSON 版本为 1，包含 `phase`、`waitingInput`、`running`、`cancelling`。状态区分 idle、loading、waiting-input、analyzing、cancelling、finished；结束或恢复后不保留过时的等待文件。

状态文件采用 QSaveFile 提交，读取不到、旧应用未生成或 JSON 无法解析时，原生检查工具继续沿用超时失败语义。工具超时会显示最后阶段和等待读取的输入，结束后清理伴随文件。正常启动不创建该状态记录。`finished` 包括取消等终态，不表示严格验收通过；原有成功回执仍要求完成 CDC 分析且结果属于当前工程。

## 本机证据

macOS 15.3.1 arm64，Apple Clang 17，Qt 6.10.3。

1. 独立 POSIX 探针对同一份公开测试工程分别执行 stat、O_EVTONLY 打开、O_RDONLY 打开。工程文件、工程目录和 Desktop/Codex 均返回成功，工程文件可读；Desktop 目录自身的 stat 成功，两种打开均超过单次 2 秒观察窗口。超时进程由探针驱动程序结束，没有读取或列出 Desktop 中的其他文件。
2. 当前发布包 7036764 原生打开 Desktop 下的 sync.ocdc，20 秒未完成分析，正常退出。
3. 带状态记录的原生测试包复现相同超时，明确显示 waiting-input，等待路径是该工程的 project.f。此时已读过工程清单入口 sync.ocdc，尚未进入 HDL 分析。实例正常退出。
4. 相同公开 fixture 复制到临时目录，原生冷打开 sync.ocdc、热打开 tap.ocdc 都完成分析，保持可见窗口四秒并正常退出；伴随状态最终为 finished、running=false、cancelling=false、waitingInput 为空。

这些结果定位到不同位置及不同启动方式下的文件访问差异，不能证明具体 TCC 策略、磁盘故障或系统授权弹窗的根因。文件夹选择后的原生恢复效果仍待实际观察，不自动批准或重设系统权限。

## 回归

复用 gui.project_folder_recovery 的嵌套 FIFO 反例，核对记录中的实际等待文件（含 <&>）、运行标志、恢复结束状态及旧等待路径清除，并继续验证取消、原工程打开/F5 重试、后到文档与关闭。专项通过，用时 6.11 秒。

完整 CTest 1,130/1,130 通过，用时 52.64 秒；监控确认 164 项桌面测试全部串行、桌面进程峰值一，结束后无残留。Objective-C 检查工具通过 -Wall -Wextra -Werror 编译。

本轮不修改正常用户流程、CDC 引擎或严格验收策略 280，不重打分发包。Latest 中的 7036764 仍是已验证的最新安装包。本轮增强供本地原生验证与后续排障使用。

## 复现

```sh
cmake --build "$BUILD" --config Release --parallel 6
ctest --test-dir "$BUILD" -C Release --parallel 6 --output-on-failure --no-tests=error
OPENCDC_MACOS_CHECK_COLD_PROJECT="$FIXTURE/clean/sync.ocdc" \
OPENCDC_MACOS_CHECK_WARM_PROJECT="$FIXTURE/unsafe/tap.ocdc" \
  bash tools/macos/check-app-launch.sh "$INSTALLED/OpenCDC.app"
```

构建和原生测试继续使用临时目录的工作副本，工作区源码保留原位置。完整测试、探针、正反原生打开日志保存在发行工作区 native-file-open-status 目录。未推送 GitHub，未验证其他平台。
