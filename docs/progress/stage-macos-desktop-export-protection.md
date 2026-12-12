# macOS 桌面导出路径保护

桌面端导出 HTML、CSV、建议 SDC、SVG 和 PNG 前，共用命令行的报告目标检查。检查同时保护当前工程清单和上次分析所记录的输入，包括 HDL、约束、豁免、厂商配置及分析发现的 include。错误消息给出冲突的输出和输入路径。

在分析后另存工程时，两个清单都会受到保护。CSV 会在写入任何表之前检查全部四个目标，拒绝通过符号链接、硬链接或目标卷文件名规则指向同一文件的目标。检查依据导出时的路径状态和分析已知输入。

## 复现与回归

在临时工程运行桌面自测。基线允许五种导出覆盖分析时使用的清单或另存后的清单，其中建议 SDC 经符号链接覆盖，CSV 经硬链接覆盖。

候选桌面自测核对具体冲突文件、原清单字节和链接身份。第四个 CSV 目标与工程冲突时，前三个表均未创建。两个 CSV 目标经悬空符号链接指向同一未创建文件时，导出在创建任何表之前被拒绝。独立目标的五种导出由桌面冒烟测试覆盖。

CLI 继续使用相同的退出码和错误消息。另以实际存在的同一文件测试了 APFS 上的大小写别名和两种 Unicode 规范形式，CLI 均拒绝导出，源清单字节保持一致。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。936 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

固定语料的 109 个 HDL 工程配置与基线一致，包括退出码、诊断、展开、RTL、CDC、时钟模型、Strict CDC 判定和建议约束。分析 JSON 通过命名管道接收。

只读挂载 DMG 并完整解包 TGZ，校验 arm64、应用 ad hoc 签名和 SHA-256。两份包的 CLI 都通过固定 DVI 工程的导出检查。两份包的桌面应用在 Cocoa 下验证了冲突拦截、工程保存和五种格式的正常导出。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/desktop-export-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/desktop-export-packages"
```
