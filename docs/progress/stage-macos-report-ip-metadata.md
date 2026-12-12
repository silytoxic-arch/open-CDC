# macOS 报告导出的 IP 输入保护

分析阶段记录实际读取的 IP 配置、端口描述和模型文件，供 CLI、桌面端和豁免审计的报告路径检查使用。覆盖 Vivado 的同名 XML、综合桩、MIG 项目文件、IP 仓库组件 XML、块设计读取的接口描述、core container 和检查过的生成 HDL，以及 Gowin 读取的同名 `.ipc`。文件是否进入最终模型与是否保护分开判断。建模失败和命中 IP 仓库索引缓存时，也会保留相应的路径记录。

记录与本次分析结果同生命周期。报告和工程清单沿用原格式，分析判定沿用原策略。选择独立输出路径仍能生成报告。

## 复现与回归

临时 Vivado IP 的 XML 用于端口解析。基线分析成功生成 IP 模型，却允许 JSON 导出覆盖该 XML。候选版拦截直接目标、符号链接和硬链接，XML 字节保持原样，同次要求的 HTML 也未创建。

CLI 回归逐个对照 XML、综合桩、MIG 配置、仓库组件描述、Gowin `.ipc` 和块设计接口文件的 SHA-256。块设计用例在读取接口描述后建模失败。仓库缓存用例先由未收集路径的调用建立索引，再检验第二次调用仍保护索引实际读取的组件文件，包括无法识别的描述。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。936 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

最终 CLI 的 109 个 HDL 工程配置与基线一致，包括退出码、诊断、展开、RTL、时钟分析、CDC、Strict CDC 判定和建议约束。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 arm64、应用 ad hoc 签名和 SHA-256 校验。包内 CLI 通过 IP 输入覆盖回归，Cocoa 桌面端通过常规导出和工程编辑自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/report-ip-metadata-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/report-ip-metadata-packages"
```
