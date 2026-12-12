# macOS 卷文件名检查

macOS 命令行导出现在会比较尚未创建的路径在目标卷上的文件名身份。检查在最近的现有父目录内短暂创建一个私有目录，使用文件系统提供的身份判断所需路径组件是否等价，随后删除探测目录。同一次导出遇到报告之间、报告与输出目录之间、或报告与配置中缺失的输入之间的冲突时，返回 2 并指出路径。检测在写入报告前执行。探测需要在目标父目录中创建临时目录的权限。

## 复现与回归

在默认 APFS 卷上，基线对尚未创建的 `Result.report` 导出 JSON 并对 `result.report` 导出 HTML，返回 0。两个路径的 inode 一致，文件最终为 HTML。候选版本返回 2，两个目标均未创建。

分别挂载大小写敏感和大小写不敏感的 APFS 测试卷。大小写敏感卷上，名称仅大小写不同时可以创建两份报告，分别验证 JSON 和 HTML 内容。两种卷都按自身规则处理 Unicode 预组字符和组合字符。测试也覆盖大小写折叠带来的别名、尚未创建的父目录、CSV 目录冲突、悬空符号链接、与缺失约束同名的建议输出，以及探测目录清理。

另以 1022 字节的导出路径复核了默认 APFS 卷上的大小写冲突。命令返回 2，父目录中没有留下文件或探测目录。

同一目录中的 24 次并行导出各自使用不同的目标。全部 48 份 JSON 和 HTML 报告均通过格式检查，目录中没有残留探测文件。

以同版 CLI 对比 Verilog、SystemVerilog 和 VHDL 固定语料中的 109 个工程配置。分析退出码、诊断、展开结果、RTL、CDC、时钟模型、Strict CDC 判定和建议约束文本均与基线一致。JSON 报告通过命名管道读取。

## 本地 macOS 构建与验证

在 macOS 15.3.1 arm64 上用 Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3 构建 Release，启用警告即错误。936 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

只读挂载 DMG 并完整解包 TGZ。验证两包的 arm64 架构、应用本地 ad hoc 签名和 SHA-256。两包的 CLI 分别通过两种 APFS 卷的回归以及固定 DVI 工程的输入保护测试。两包的桌面应用均以 Cocoa 打开有效工程并通过 Strict CDC。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/report-output-case-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/report-output-case-packages"
```
