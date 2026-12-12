# macOS 链接工程保存保护

桌面端通过原生工程的符号链接保存时，先解析各级入口，再按路径顺序锁定涉及的目录。持锁期间重新核对链接链，并检查沿途各入口是否有未完成的豁免事务。发现事务时返回 `PRJ-RECOVER`，提示用户重新打开工程恢复。写入过程中继续核对实际目标以及已打开清单的版本。

## 复现与回归

基线 `41de40c` 在中间链接旁已有待恢复日志或目录正被锁定时，仍会向最终目标写入并报告成功。如果随后恢复的事务把中间链接替换为清单，用户经原入口重开时会看到另一份清单。

定向回归覆盖中间入口的待恢复日志、被占用的目录，以及解除上述条件后重试。测试用同一目录下的两层链接检查重复目录锁，核对保存失败时保留清单字节和编辑快照，并在重试后通过原路径读回保存结果。

本机向烟雾测试工程注入中断，让豁免文件提交后停在中间清单发布之前。桌面保存入口返回 `PRJ-RECOVER`，实际清单、链接和事务文件均原样保留。重新打开恢复后，用户可以保存编辑，原清单保持原样且恢复的豁免仍可审计。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。`[project]` 定向回归的 23 个用例和全部 944 项本机 CTest 均通过。软件版本为 0.96.1，Strict CDC 策略版本为 152。

对照分析 109 个 SystemVerilog 和 VHDL 工程配置。退出码、诊断、展开、RTL、时钟分析、CDC 数据、Strict CDC 判定和建议 SDC 均与基线一致。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 ARM64 架构、应用 ad hoc 签名和 SHA-256 校验。包内 CLI 通过验收、导入及豁免恢复测试，Cocoa 应用通过启动、工程编辑和豁免自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 build/bin/opencdc_tests '[project]'
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/linked-project-save-guard-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/linked-project-save-guard-packages"
```
