# macOS HDL 源文件诊断

基线 `9c4192f` 在工程将目录列为 HDL 文件时，SystemVerilog 诊断为文件不存在，VHDL 诊断为读取失败。两个诊断都把路径写在消息正文内，诊断位置字段为空。使用临时工程分别引用实际存在的 `input.sv` 和 `input.vhd` 目录，CLI 复现了差异。

两个前端共用源文件检查。确实找不到的输入继续使用 `FE-FILE-NOT-FOUND`。目录或其他非普通文件使用 `FE-FILE-READ`，并说明需要普通 HDL 文件。查询或打开文件时能取得系统错误的路径会保留系统错误文字。诊断位置包含源路径，CLI、JSON 和桌面消息表都能读取该字段。Strict CDC 策略版本为 267，这些输入错误会阻止分析结果通过验收。

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
export LC_ALL=en_US.UTF-8
cmake --build build --config Release --target opencdc opencdc_tests opencdc-gui --parallel 2
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R 'HDL frontends identify|Missing source file yields|retains source reads after|gui\.(project_file_open|message_search)$'
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

CLI 分别对 SystemVerilog 和 VHDL 复测同名目录、循环符号链接和缺失路径。六个用例均返回 1，Strict CDC 验收失败，JSON 记录完整路径和对应的错误代码。目录的 Unicode 名称按原样呈现。

首次链接测试程序以及首次语料比较受到磁盘空间不足影响。复测使用内存卷存放链接输出、分析临时目录和比较报告。针对性 CTest 通过 6 项，用时 25.24 秒。从本地 SystemVerilog 和 VHDL 语料选取 109 个现有配置，再加入 Gowin Cam2DVI 网表工程。逐一比较基线和候选，共 110 个配置。去除运行时间后，两版的全部 JSON 字段、诊断顺序、建议 SDC 和退出码逐项一致。

全量 CTest 串行通过 1098 项，用时 78.44 秒。更新后的 arm64 应用签名校验通过，唯一的原生测试实例主窗口连续可见四秒后正常退出。内存卷卸载后恢复了测试目录和开发版 GUI。由于磁盘空间不足，测试可执行文件以 `opencdc_tests.gz` 保存在本机阶段证据目录中。
