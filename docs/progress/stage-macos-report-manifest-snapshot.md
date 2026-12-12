# macOS 符号链接改向后的清单导出保护

报告路径检查同时核对当前和已分析工程的入口、以及对应的清单快照记录的实际路径。打开或另存时记录的目标在链接改向后继续受保护。入口此时指向的文件也纳入检查。路径检查在快照入口与工程入口一致时引用该快照。

HTML、CSV、建议 SDC、PNG 和 SVG 通过同一个路径检查。命令行分析导出和豁免审计使用分析快照。另存后继续查看旧结果时，桌面端和示意图均能同时核对新保存的清单及分析读取的清单。

## 复现与回归

基线 `dda2fc9` 通过符号链接分析一份临时清单，再通过第二个链接另存到另一份临时清单。将两个链接改向后，基线允许 HTML 覆盖分析清单，并经另一个符号链接将建议 SDC 写进另存清单。两个文件的字节均发生变化。

Cocoa 编辑自测核对两个原目标和链接的新目标，覆盖直接目的文件、符号链接、硬链接及整个 CSV 批次。它还核对 PNG 和 SVG 的清单保护，并验证独立 HTML 路径能够导出。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。943 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略版本为 152。

两个 CLI 对照分析 109 个 SystemVerilog 和 VHDL 工程配置，均启用严格验收并导出 JSON 和建议约束。退出码、诊断、展开、RTL、时钟分析、CDC 数据、Strict CDC 判定与建议约束均一致。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 arm64、应用 ad hoc 签名和 SHA-256 校验。两个包内的 Cocoa 应用均通过改向链接的导出保护回归，CLI 通过验收、工程导入和豁免自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --edit-test ../worktree/examples/smoke/smoke.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/report-manifest-snapshot-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/report-manifest-snapshot-packages"
```
