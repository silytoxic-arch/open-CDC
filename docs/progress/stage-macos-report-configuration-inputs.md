# macOS 报告导出的配置输入保护

工程加载会记录实际读取的配置文件路径，并交给 CLI、豁免审计和桌面端共用的报告路径检查。保护覆盖 Quartus 的项目入口、当前修订、`.qip` 和已读取的设置脚本，Gowin 的综合设置 JSON，Diamond 的 `.ipx`，FuseSoC 查找时读取的 `.core`，以及 OpenCDC 清单引用的嵌套 HDL 文件清单。

导出检查在第一次写入前执行。直接路径、符号链接和硬链接指向已读取配置时，程序拒绝导出并指出冲突文件。配置路径保存在本次会话及分析结果中，另存项目时继续保留。项目清单和分析报告的格式沿用原版本。

## 复现与回归

在 Quartus 示例工程的临时副本中，基线将 JSON 报告写入 `demo_pll.qip`，覆盖了输入。修复后，原文件、符号链接和硬链接三种目标均被拒绝，原配置保持原字节。同次请求的 HTML 也未创建。豁免审计会拦截通过符号链接的覆盖。选择独立目标时，原工程的分析和 JSON 导出正常。

CLI 回归覆盖原生嵌套文件清单、Quartus 修订及两类间接脚本、Gowin 工程设置、Diamond IP 描述和 FuseSoC 依赖。各用例比较导出前后的 SHA-256，并检查第二份报告仍未创建。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。936 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

最终 CLI 的 109 个 HDL 工程配置与基线一致，包括退出码、诊断、展开、RTL、时钟分析、CDC、Strict CDC 判定和建议约束。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 arm64、应用 ad hoc 签名和 SHA-256 校验，包内 CLI 均执行了配置覆盖回归，Cocoa 桌面端通过常规导出自测。本机构建还直接用 Quartus 示例通过了桌面冒烟测试。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/report-config-inputs-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/report-config-inputs-packages"
```
