# 在分析前核验工程清单的字段和整数

基线为本地提交 `af67d8b`，OpenCDC 0.96.1、Strict CDC 策略 151。复制一份有跨域的工程，在 `sources` 后写入解码后同名的字段并指向干净版本。基线采用后一份源文件，Strict CDC 返回 0。给同一路径重复设置 `minSyncStages` 为 2 和 1 时，基线采用 1，同样通过验收。

基线也会把清单的 `version` 或 `minSyncStages` 中的整数 `4294967297` 转为 32 位的 1。给清单写入 `1e400` 时，基线 CLI 因未捕获的 JSON 数值异常退出 134。

策略 152 的工程清单与豁免文件共用重复字段检测。字段名在 JSON 转义解码后比较，顶层和嵌套对象同样校验。重复字段报告 `PRJ-SCHEMA` 并定位到包含该字段的对象。解析溢出报告 `PRJ-PARSE`。工程版本和整数分析选项在转换成内部类型前核对范围，整数宏和顶层参数保留原有十进制值。

CLI 在加载 HDL 前拒绝有问题的工程，返回 2，并保留已存在的项目文件。在新的输出路径上，失败的命令不会生成分析报告或豁免文件。专项场景覆盖有效清单、转义后的同名源字段、嵌套选项、重复豁免列表、越界版本、越界同步级数和浮点解析溢出。单元测试另核对有符号和无符号的 64 位整数边界、跨对象重复使用同一字段名和错误所在的行列。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 的固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，Apache-2.0 许可证，器件 `GW5AST-LV138FPG676AES`。保持原 DVI TX 网表和已验证的 `cam2dvi_tx` 封装。临时工程清单先指定异步时钟约束，再通过第二个 `constraints` 指定派生时钟约束。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

原异步配置报告六条跨域，基线与候选均返回 3。重复字段的版本在基线上只保留派生时钟约束，跨域降为零条且返回 0。候选在读取工程清单时报告 `PRJ-SCHEMA`，返回 2。

对比 109 个固定 SystemVerilog 和 VHDL 工程配置。诊断、跨域结果、验收结论和建议 SDC 均与基线一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误。936 项本机 CTest 全部通过。

只读挂载 DMG 后，包内 CLI 和 Cocoa 复核一个有效清单和六个应拒绝的场景。完整解包 TGZ 后，复核重复同步级数选项被拒绝。两包验证 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^(cli\.strict_cdc_check|cli\.waive|unit\.(Project JSON|parseProjectJson|Duplicate JSON waiver fields))' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/project-json-integrity-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/project-json-integrity-packages"
```
