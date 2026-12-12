# 拒绝含重复字段的豁免文件

基线为本地提交 `96124e3`，OpenCDC 0.96.1、Strict CDC 策略 150。在已到期的豁免中加入第二个 `expires`，并将第二个字段名写成 `"\u0065xpires"`。基线把第二个空值用于分析，豁免命中一次，Strict CDC 返回 0。顶层重复声明 `waivers` 时，基线也会用最后一份列表通过验收。执行添加豁免的命令会把重复字段静默合并并改写文件。

策略 151 的分析、审计和编辑使用同一套 JSON 字段校验。每个对象的字段名在解码后必须唯一。检测到重复时，报告 `WAIVER-SCHEMA`，位置指向包含该字段的对象，问题文件中的全部记录均排除出匹配。独立的合规文件仍可以参与匹配，Strict CDC 保留问题文件造成的阻断。添加、更新和删除豁免都保留问题文件原始字节。

专项验证覆盖了有效文件、转义后重复的到期字段、重复的顶层列表、重复的路径选择器、嵌套注释对象以及与独立有效文件混用。重复字段的最小工程不再命中豁免，Strict CDC 返回 1，`waivers --fail-on invalid` 返回 4，`waive` 编辑返回 2。测试对编辑前后的豁免文件和项目文件核对 SHA-256。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，Apache-2.0 许可证，器件 `GW5AST-LV138FPG676AES`。保持原 DVI TX 网表和 [控制依赖阶段的临时封装](stage-macos-control-dependency-fingerprint.md)，向使能跨域的已到期豁免写入第二个同名字段。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

基线接受该豁免并命中一次，其他未豁免的路径仍使 Strict CDC 返回 3。候选报告定位到第 4 行第 5 列的对象，豁免命中零次，Strict CDC 因豁免文件错误返回 1。

对比 109 个固定 SystemVerilog 和 VHDL 工程配置。诊断、跨域结果、验收结论和建议 SDC 均与基线一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误。935 项本机 CTest 全部通过。

只读挂载 DMG 后，通过包内 CLI、Cocoa 界面和 HTML 复核六个豁免文件场景，另核对审计命令的退出码。完整解包 TGZ 后复核重复到期字段的阻断。两包验证 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^(cli\.strict_cdc_check|cli\.waive|cli\.waiver_audit|unit\.Duplicate JSON waiver fields)' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/waiver-json-uniqueness-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/waiver-json-uniqueness-packages"
```
