# macOS 工程保存的输入文件保护

保存或另存工程时核对实际写入目标。检查覆盖草稿与当前工程列出的源文件、约束、豁免及导入配置，也覆盖上次分析实际读过的 Verilog 头文件、IP 文件和约束子文件。直接目标和符号链接、硬链接使用报告导出共用的路径判定。检查在工程目录锁内、写入准备之前执行。

原工程清单及其可写别名仍允许保存并核对清单版本。被拒绝的保存保留输入文件、工程和已完成的分析结果。另存到独立目标仍可重新打开。

## 复现与回归

基线 `7e575b8` 把一个指向 `top.v` 的 `.ocdc.json` 符号链接作为另存目标，保存返回成功，HDL 文件被替换为工程 JSON。回归覆盖直接路径及两个链接类型、草稿中移除的源文件和约束、分析实际读取的头文件，以及独立清单的保存和重开。Cocoa 工程编辑自测也对承载 HDL 输入的保存别名执行拒绝检查。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。工程保存专项通过 2 个用例共 44 个断言，941 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略版本为 152。

使用两个 CLI 对照运行 109 个 SystemVerilog 和 VHDL 工程配置，均将 JSON 和建议约束写出。退出码、诊断、展开、RTL、时钟分析、CDC 数据、Strict CDC 判定及建议约束均一致。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 arm64、应用 ad hoc 签名和 SHA-256 校验。包内 Cocoa 桌面端通过工程保存保护、工程编辑和报告导出自测，CLI 通过验收、工程导入和豁免用例。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
build/bin/opencdc_tests 'Desktop project save protects*'
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --edit-test ../worktree/examples/smoke/smoke.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/project-save-input-guard-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/project-save-input-guard-packages"
```
