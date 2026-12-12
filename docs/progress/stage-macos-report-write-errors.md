# macOS 命令行报告写入错误

分析 JSON、设计 IR、HTML、CSV、SVG、建议 SDC 和豁免审计 JSON 共享文件写入及关闭检查。打开或关闭报告失败时，CLI 返回 2 并指出失败路径。需要创建的报告目录出错时也返回 2，包括本次没有 SVG 可生成的情况。成功提示在该次导出的文件关闭后产生。失败的输出可能留下空文件或部分内容。

## 复现与回归

通过系统文件大小限制让报告文件成功打开，但写入失败。基线为 IR、CSV、SVG、建议 SDC 和豁免审计 JSON 返回 0 并打印成功提示，输出大小为 0 字节。分析 JSON 已返回 2，HTML 返回 2 但缺少路径诊断。候选版本对七种输出均返回 2，给出相应路径，并省略该报告的完成提示。对没有跨域路径的工程，以普通文件充当 SVG 目录时，基线也会返回成功。候选版本指出目录错误并返回 2。

在独立的 12 MB APFS 映像中写入测试填充文件直到系统返回 `ENOSPC`，然后向已准备的空 IR 目标导出。基线保留 0 字节并返回 0，候选版本返回 2 并指出目标，省略完成提示。测试结束时删除填充文件并卸载映像。

在另一例中允许写入 1024 字节。长度为 6754 字节的 HTML 报告写到 1024 字节后失败，CLI 返回 2 并指出目标。

使用与安装包一致的 CLI 对比 109 个固定 HDL 工程配置。退出码、诊断、展开、RTL、CDC、时钟模型、Strict CDC 判定和建议约束文本与基线一致。命名管道继续用于接收流式 JSON 报告。

## 本地 macOS 构建与验证

在 macOS 15.3.1 arm64 上使用 Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3 构建 Release，启用警告即错误。936 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

只读挂载 DMG 并完整解包 TGZ。两包均通过 arm64 架构、应用本地 ad hoc 签名和 SHA-256 验证。包内 CLI 复跑了写入故障回归和固定 DVI 工程导出。包内桌面程序均以 Cocoa 打开有效工程并通过 Strict CDC。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/report-write-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/report-write-packages"
```
