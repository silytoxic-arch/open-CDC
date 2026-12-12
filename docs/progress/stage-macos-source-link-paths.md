# macOS CDC 路径详情中的源码链接

基线 `63f6429` 将源码路径直接拼进链接。真实文件名中的字面 `%20` 会被当作 URL 转义处理。含中文及这些字符的临时工程可以分析，但点击路径详情的源码链接无法打开指定文件和行。

路径详情把行号和文件路径分别放进 URL 的结构化字段。编码链接时保留文件名中的原始字符，点击时分别解码两项。无法解析的源码链接或关联路径编号不会改变当前选择。

## 复现与回归

在临时目录复制烟雾工程，将四个 HDL 文件改名为包含中文、空格、`%20`、`#`、`?`、`&`、`+` 和冒号的文件名。Cocoa 自测从实际渲染的路径详情提取源码链接并触发跳转，核对起点和终点的文件及高亮行。普通工程、关联路径选择和无效链接也经过回归。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。定向 Cocoa 自测与全部 948 项本机 CTest 均通过。应用版本为 0.96.1，Strict CDC 策略版本为 152。CLI 与通过 109 个真实工程配置对照的构建逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 ARM64 架构、应用 ad hoc 签名和 SHA-256 校验。两个包内的 Cocoa 应用均通过特殊文件名工程的源码链接回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa cmake "-DEXE=$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    "-DWORK=$PWD/source-link-paths-candidate" "-DEXAMPLE_DIR=$PWD/../worktree/examples/smoke" \
    -P ../worktree/tests/cli/RunSourceLinks.cmake
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/source-link-paths-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/source-link-paths-packages"
```
