# macOS 桌面报告写入保护

HTML、CSV、建议 SDC、SVG 和 PNG 复用 macOS 原子写入器。导出仍先检查工程输入和其他输出。普通文件在实际目标目录完整写入并关闭后才发布。文件失败时保留该文件的旧内容与元数据，新的目标也不会留下空文件。PNG 先完成编码，再写出编码后的字节。

CSV 逐个发布文件，某个表失败时，前面已发布的表仍有效。SVG、PNG、建议 SDC 和 CSV 对管道与多硬链接输出沿用直接写入语义。符号链接会指向原目标，普通目标成功更新时保留权限和用户扩展属性。

## 复现与回归

将进程可写的文件长度设为零。基线清空了已有的建议 SDC、首个 CSV、SVG 和 PNG，并留下空的建议 SDC 新文件。候选版向每个失败调用报告目标路径，保留原字节和符号链接，无新输出或暂存文件。解除限制后五种导出均成功替换文件，PNG 也能正常解码。

通过符号链接对真实 APFS 压缩的 SDC 注入同样的故障。失败时保留文件内容和压缩标记。成功重试后生成普通 SDC，继续使用 `0640` 模式并保留测试扩展属性。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。936 项本机 CTest 全部通过，桌面编辑回归中的三份工程均执行了真实压缩文件检查。软件版本为 0.96.1，Strict CDC 策略为 152。

本轮 CLI 与上一轮通过 109 个固定 HDL 工程配置对照的二进制逐字节一致。两次构建的 CLI SHA-256 均为 `814bccf8a855e148f18ec7cf3792189933a4becb1de4020af32f2f74b8d112ed`。

只读挂载 DMG 并完整解包 TGZ，校验 arm64 架构、应用 ad hoc 签名和 SHA-256。两个包里的桌面应用都在 Cocoa 下通过正常导出、写入故障及真实压缩报告回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/atomic-desktop-export-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/atomic-desktop-export-packages"
```
