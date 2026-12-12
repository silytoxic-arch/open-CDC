# macOS 链接工程的豁免附件恢复

原生工程通过符号链接打开时，工程加载会在跟随每一层链接前检查该入口的豁免附件事务，最终也检查实际清单。如果恢复把某个链接入口替换为已暂存的清单，本次打开会读取恢复后的清单。恢复继续核对事务记录的文件身份与卷身份。

豁免写入重新读取清单时，会根据已持有的目录锁所对应的设备和 inode 判断是否可以直接恢复。发现未完成事务且其目录锁被占用时，审计可以读取已发布的清单，写入会报告 `PRJ-RECOVER`。

## 复现与回归

基线 `5d53aa2` 在豁免文件发布后、工程清单发布前中断。通过两层跨目录链接重开时，审计显示零条豁免，实际清单旁的恢复日志和暂存文件仍在。

命令行回归覆盖通过两层链接打开并恢复实际清单、继续添加豁免，以及恢复登记在中间链接入口的清单。测试核对豁免内容、恢复文件的清理、链接状态与原清单内容。本机并发检查核对了目录被锁定时的审计、写入中止，以及另一个编辑进程取得目标目录锁后完成恢复并追加豁免。绝对路径链接可以打开，悬空链接和循环链接返回 `PRJ-OPEN`。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。定向豁免回归和全部 943 项本机 CTest 均通过。软件版本为 0.96.1，Strict CDC 策略版本为 152。

本机 Cocoa 应用经两层链接打开中断保存的 smoke 工程，完成分析和界面自测。两个链接保留，恢复日志和暂存文件清理，随后审计可读取恢复的豁免。

用基线和本次构建对照分析 109 个 SystemVerilog 和 VHDL 工程配置。退出码、诊断、展开结果、RTL、时钟分析、CDC 数据、Strict CDC 判定和建议 SDC 均一致。

只读挂载 DMG，并完整解包 TGZ。两个包均通过 ARM64 架构、应用 ad hoc 签名与 SHA-256 校验。包内 CLI 通过导入、严格验收和豁免恢复回归，Cocoa 应用通过启动、工程编辑和豁免自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 cmake -DEXE="$PWD/build/bin/opencdc" -DWORK="$PWD/linked-waiver-recovery-candidate-cases" \
  -DEXAMPLE_DIR="$PWD/../worktree/examples/cdc_advanced" -P ../worktree/tests/cli/RunWaive.cmake
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/linked-waiver-recovery-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/linked-waiver-recovery-packages"
```
