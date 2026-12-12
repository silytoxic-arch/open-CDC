# 在 Tcl 条件中使用已验证的时钟周期

基线为本地提交 `f964dd2`，OpenCDC 0.96.1、Strict CDC 策略 103。最小工程从原始 PCIe 配置得到 4 ns，并使用 `PERIOD == 4` 过滤时钟引脚。Tcl 的 `lindex` 取得了确定的时钟对象，但随后的 `get_property PERIOD` 返回待解析值。基线报告 `CON-TCL-DEFERRED-CONDITION`，输出时序例外未执行。

策略 104 在读取模型时钟周期时核对当前的名称、物理源和已验证的周期属性。`get_property PERIOD` 可直接返回确认的数值，也支持已确认集合的 `-min` 和 `-max`。后续声明变更后，旧对象的周期需重新确认。缺少证据时继续报告待解析条件，影响同一表达式的任一成员未知时保留整项待解析。

## 回归

- PCIe 用例用 4 ns 对象和另一个 13 ns 已声明时钟验证单值、最小值和最大值。条件应用输出例外，黑盒覆盖继续阻断 Strict CDC。
- 把所选 BUFR 时钟的名称用于另一物理源后，旧对象的数值条件仍然待解析，报告保留原始跨域输出。
- Taxi 和 Corundum 测试使用与策略 103 固定工程复现相同的上游提交、器件、HDL、板级约束和原始 PCIe 配置。工程副本在原有约束之后加载以下验证片段。[原始工程配置](stage-macos-pcie-user-clock-config.md)

```tcl
set connected [get_clocks -of_objects [get_nets pcie_user_clk] -filter {PERIOD == 4}]
if {[get_property -min PERIOD $connected] == 4} {
    set_max_delay -datapath_only 4 -from $connected -to $connected
}
```

两个工程的基线均报告一条待解析条件。策略 104 均执行了分支并记录已解析的 4 ns 同域限值。Taxi 的 603 条路径和 Corundum 的 215 条路径各自逐项对比一致。两个工程仍有原有的严格验收阻断项，退出码分别为 5 和 3。

对比固定 SystemVerilog 和 VHDL 语料中的 109 个原始工程配置。诊断、CDC 路径、严格验收判定和建议 SDC 均一致。5 个工程的 139 条最大延时在约束读取时已经得到数值，因此 JSON 的 `origin` 从 `deferred` 变为 `literal`。逐条核对了限值、端点、源位置和解析状态。

## 本地构建与安装包

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，931 项 CTest 全部通过。使用 DMG 内的 CLI 和原生 Cocoa GUI 复验条件生效与重新绑定两个用例，并核对 DMG 和压缩包的 arm64 程序、应用本地签名、安装文档和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-proved-period-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-proved-period-packages"
```
