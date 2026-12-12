# macOS 嵌套 RTL 文件清单刷新

基线 `a427fad` 的 Cocoa 自测确认，保持原生工程清单字节不变并修改嵌套 `.f` 的 RTL 条目后，**Analysis → Run** 仍使用原有源文件。此时取消重跑也会保留按旧配置生成的结果。

Run 现在比较重新解析得到的 RTL 文件及顺序、VHDL 库、包含目录、宏、语言和文件清单诊断。展开结果有变化时，窗口采用新配置并清除旧结果。只有注释等无影响的变化时，取消后仍能浏览上一轮结果。无法读取嵌套清单时，Messages 显示 `PRJ-FILELIST`，并停用旧报告。

重读期间新发现的配置文件会纳入导出保护。即使更换了内层清单但展开配置等价，保留的旧报告和示意图也无法覆盖之前或现在引用的清单。

## 回归验证

`gui.file_list_refresh` 启动实际 Run 动作，核对两个异步时钟之间的路径。它覆盖仅修改注释、替换嵌套清单的 RTL 文件、仅改宏使目的寄存器从 `top.q` 切换到 `top.stage`、诊断更新、清单改向后的导出保护，以及内层清单丢失后修复重跑。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

15 项定向 CTest、963 项完整 CTest 和原生 Cocoa 自测均通过。

用前一阶段 TGZ 中的 CLI 对照 109 个固定的 SystemVerilog 和 VHDL 工程配置。退出码、诊断、展开、RTL、时钟分析、逐条 CDC 路径、Strict CDC 判定和建议 SDC 均一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过应用 ad hoc 签名和 SHA-256 校验，包内 Cocoa 应用均通过清单刷新和报告防覆盖回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" --file-list-refresh-test
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/nested-file-list-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/nested-file-list-packages"
```
