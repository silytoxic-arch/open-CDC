# macOS Vivado 网络正则选择

以 `dad1b28` 和 Strict CDC 策略 152 为基线。Analog Devices HDL 的 AD9084 VCU118 工程在原始 XDC 第 112 行用 `get_nets -hierarchical -regexp` 选择路径经过的网络。原文件来自固定提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`，采用 ADIBSD。在最小 RTL 中单独执行原网络查询，基线返回空集合。候选找到了 `IOBUFDS_inst/I` 和 `IOBUFDS_inst/T`，排除同前缀的 `T_extra`。另一个单元用例加入 `IBUFDISABLE` 并验证三个分支均能命中。[ADI 原始 XDC](https://github.com/analogdevicesinc/hdl/blob/c9a501d87a420d2e28aa9d931557bdb4122f3c4f/projects/ad9084_ebz/vcu118/timing_constr.xdc#L111-L112)

Vivado 模式使用 macOS 系统 Tcl 编译正则并匹配完整名称。普通查询从当前实例读取局部网络名，`-hierarchical` 在当前实例及后代中查找完整层次名。查询保留每个匹配位的物理身份和 HDL 声明的下标，重叠正则命中的同一位只返回一次。无法编译的表达式报告解析错误。与 `-filter`、`-of_objects` 或 `-segments` 的组合继续报告未建模。原始 XDC 的 `-through` 路径例外仍触发 Strict CDC 阻断。该阶段验证了选择器，整板项目及经过多个中间端点的例外需要单独验证。[AMD Vivado get_nets](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/get_nets)

## 验证

用例覆盖原始表达式、大小写选项、当前实例的边界、升序向量、单比特向量、无匹配和非法正则。另一个 CLI 用例在子模块的匹配网络上创建实际时钟，验证 Strict CDC 通过。macOS 15.3.1 arm64 使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。版本为 OpenCDC 0.96.1，Strict CDC 策略 153。

专项单元用例 10 条断言通过，完整 CTest 992 项通过。把原始 XDC 的 `-through` 例外放回最小工程后，新旧 CLI 均报告 3 条跨域和相同的阻断项，退出码均为 5。

对照本地固定的 SystemVerilog 和 VHDL 语料共 109 个工程配置。跳过策略版本字段后，诊断、时钟、CDC 路径、建议 SDC 和验收结果一致。新旧两版均报告 2,856 条 `CDC-UNDRIVEN`。

本地 DMG 和 TGZ 均通过 arm64 架构、应用签名、系统 Tcl 链接和 SHA-256 校验。分别从挂载的 DMG 和解压的 TGZ 启动原生 Cocoa 应用，时钟目标工程通过 Strict CDC，Messages 搜索回归通过。两个包的 CLI 均通过完整 Strict CDC 验收。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
build/bin/opencdc_tests 'Vivado net regexps*'
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-net-regexp-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-net-regexp-packages"
```
