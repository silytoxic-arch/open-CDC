# macOS CLI 导出路径冲突

`opencdc analyze` 和 `opencdc waivers --json` 在打开报告文件前检查目标。遇到已知工程输入或另一份本次导出报告占用相同路径时，命令返回 2 并指出冲突。分析命令同时检查 CSV、SVG 等由参数派生的文件名以及报告目录。现有报告可在下次独立运行时更新。

检查覆盖 OpenCDC 或厂商工程入口、工程配置所列的 HDL、约束、豁免、Vivado 时钟报告与 IP 时钟配置，以及分析记录的 HDL include 和 SDC `source` 文件。已有文件的硬链接按文件身份匹配，符号链接检查也覆盖其最终目标尚未创建的情况。路径检查发生在首次写入前。范围限于分析记录中的输入及检查时可解析的路径。初版对尚未创建的文件按路径拼写比较。后续阶段在 macOS 上加入了[卷文件名检查](stage-macos-report-volume-aliases.md)。

Strict CDC 策略版本为 152，软件版本为 0.96.1。

## 复现与回归

基线对同一工程清单写入 JSON 时返回 0，JSON 与 HTML 共用目标时同样返回 0，留下 HTML。建议约束可通过符号链接覆盖原 SDC，且退出码为 0。通过指向不存在文件的符号链接分配 JSON，再用同一目标写 HTML，也能复现报告覆盖。

CLI 回归用例验证直接路径、相对路径别名、硬链接和符号链接，通过 HDL include 或 SDC `source` 加载的文件，生成的 CSV、SVG 和目录冲突，以及普通报告和豁免审计。拒绝时检查原文件的 SHA-256 和其他请求的报告是否仍未创建。

固定板级工程使用 Sipeed TangMega-138KPro-example 提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`、Apache-2.0 许可证和 `GW5AST-LV138FPG676AES` 器件。测试保留原 DVI TX 网表、现有 `cam2dvi_tx` 封装和两份 SDC，在临时工程中加入空豁免文件。两个独立目的地的 JSON 和 HTML 导出均通过 Strict CDC。基线覆盖临时工程清单，候选 CLI 拒绝覆盖工程清单、通过符号链接引用的派生时钟 SDC 和审计豁免文件，三份输入的 SHA-256 各自与运行前一致。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

使用与安装包一致的 CLI，对比 Verilog、SystemVerilog 和 VHDL 固定语料的 109 个配置。分析退出码、诊断、展开结果、RTL 和 CDC 结果、时钟模型、Strict CDC 判定以及建议约束文本与基线一致。结果 JSON 通过命名管道读取，验证现有管道导出流程。

## 本地 macOS 构建与验证

在 macOS 15.3.1 arm64 上用 Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3 构建 Release，启用警告即错误。936 项本机 CTest 全部通过。

只读挂载 DMG 并完整解包 TGZ。两份安装包均通过 arm64 架构、应用本地 ad hoc 签名和 SHA-256 检查。包内 CLI 通过固定 DVI 工程的导出检查，包内桌面程序以 Cocoa 打开有效工程并通过 Strict CDC。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/report-output-overlap-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/report-output-overlap-packages"
```
