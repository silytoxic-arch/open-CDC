# macOS Vivado 网络名称筛选

以本地提交 `838abd4` 和 Strict CDC 策略 157 为基线。ArtyS7-RPU-SoC 的 Xilinx MIG 约束第 358 行使用 `get_nets -hier -filter` 选择 IODELAY 控制器中的复位网络 `sys_rst_i`。基线拒绝 `-filter` 并跳过时序例外。[上游原始 XDC](https://github.com/Domipheus/ArtyS7-RPU-SoC/blob/a2826f5ea72b12eac3c32a40d2ba641ca9e0e32b/ArtyS7_RPU_SoC.srcs/sources_1/ip/mig_7series_0/mig_7series_0/user_design/constraints/mig_7series_0.xdc#L358)

macOS Vivado 查询支持用 `NAME` 筛选完整层次名，包括通配符、Tcl 正则和组合条件。层次搜索限于当前实例及其后代。筛选采用标量网络和展开后的压缩向量位，保留 HDL 下标和物理位，重叠模式只保留一次。依赖未建模属性、`-segments` 或 `-of_objects` 的筛选继续生成诊断。[Vivado get_nets](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/get_nets)

## 验证

固定上游提交 `a2826f5ea72b12eac3c32a40d2ba641ca9e0e32b`，板卡工程指定 `xc7s50csga324-2`。工程采用 Apache-2.0，生成的控制器 RTL 保留单独的 Xilinx 版权声明。复现使用原始 `mig_7series_v4_1_iodelay_ctrl.v` 和逐字保留的 XDC 第 358 行。独立测试顶层 `top` 在 `u_mig/u_iodelay_ctrl` 实例化控制器，设置 `REFCLK_TYPE="NO_BUFFER"`，以 10 ns 控制时钟发射复位，以 5 ns 参考时钟捕获。一路额外捕获经过控制器复位导线，另一路从同一发射寄存器直接捕获。

基线的三个跨域均在时钟关系未知时待审查。候选仍保留三个跨域，控制器复位链和经过复位导线的单拍路径均引用第 358 行，按异步分析。单拍路径触发 CDC-002，直接旁路仍为未知关系。后者的路径指纹一致，两个获得例外依据的路径按新关系得到新的指纹。基线和候选的 Strict CDC 均退出 5，候选保留未知关系、待审查路径和违规三个阻断项。两次 `--dump-ir` 逐字节一致。

CLI 专项另行验证同名前缀旁路、两个并列实例、非零向量下标、正则筛选、重叠模式、当前实例边界和未知属性阻断。两版的专项分别复现失败和通过。原生 macOS 专项 CTest 131 项通过，完整 CTest 992 项通过。

对照 109 个固定 SystemVerilog 和 VHDL 工程配置。所有配置的 CDC 路径、时钟分析、Strict CDC 判定、CLI 退出码和建议 SDC 一致，两版均报告 2,856 条 `CDC-UNDRIVEN`。Microwatt Arty A7 的 `fixed` 和 `jtag` 配置各有一条诊断文案变化，原先报告不支持 `-filter`，现在指出 `MR_FF` 属性不可用。诊断代码及验收阻断相同。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3，Release 启用警告即错误。应用版本 0.96.1，Strict CDC 策略 158。

原生 Cocoa 验证了 MIG 复现和 CLI 专项的验收判定。DMG 和 TGZ 分别通过应用签名、arm64 架构、系统 Tcl 链接、Cocoa 专项、Messages 搜索和完整 CLI Strict CDC 验收。两份构建包的 SHA-256 均通过校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-net-name-filters-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-net-name-filters-packages"
```
