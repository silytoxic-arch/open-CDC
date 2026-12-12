# macOS Vivado 寄存器经过引脚

基线 `887555c` 识别网络和层次引脚，但跳过了 Digilent 同步器原始 XDC 第 59 行的寄存器 D 引脚集合。最小 RTL 中两个寄存器和一个定时输出共用同一信号。基线无法给选中的 D 引脚添加约束依据。候选只为目标寄存器添加依据，另一寄存器和输出各自保留审查结果。[Digilent 原始 XDC](https://github.com/Digilent/vivado-library/blob/0362ce72d39eebc400fdabacff706ee7fa8ad564/module/synchronizers/example/top.xdc#L57-L59)

寄存器输入按其所有者、寄存器位和输入角色匹配。异步复位额外核对实际控制端。D、CE、R、S、CLR 和 PRE 在物理捕获点匹配。Q 按寄存器输出位匹配。经过点顺序继续从捕获端反向验证，组中的输入引脚只在所属捕获位置消费一次。总线及合并的控制路径要求覆盖所有相关成员。时钟引脚、单元对象和带边沿的经过点仍会显示需审查的诊断。[Vivado 路径例外说明](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/False-Paths)

## 验证

专项覆盖共享驱动的 D 引脚、有序和逆序经过点、Q、CE、完整和部分总线、完整和部分异步清零组，以及未建模的时钟引脚。定向 CTest 97 项通过，完整 CTest 992 项通过。

使用 Digilent 固定提交 `0362ce72d39eebc400fdabacff706ee7fa8ad564`，七条跨域全部保留。两条握手跨域从未知变为带 XDC 依据的异步。严格验收仍报告两条未验证协议路径、两条无源域连接及一条需审查路径。原生 Cocoa 复核了该工程和共享驱动用例。

同一固定版本的 MIPI CSI-2 保留 12 条跨域，其中八条获得第 34 行的依据，六条原未知关系记录改按异步分析。USB2Device 保留 135 条跨域和六项规则错误，92 条既有路径获得第 16、17 或 21 行的依据。Nexys A7 成功读取原经过引脚集合，继续报告六条无驱动依赖和四条原跨域。上述工程的 macOS 语料断言已逐个验证。[MIPI CSI-2 原始 XDC](https://github.com/Digilent/vivado-library/blob/0362ce72d39eebc400fdabacff706ee7fa8ad564/ip/MIPI_CSI_2_RX/hdl/mipi_csi2_rx.xdc#L34) · [USB2Device 原始 XDC](https://github.com/Digilent/vivado-library/blob/0362ce72d39eebc400fdabacff706ee7fa8ad564/ip/usb2device_v1_0/src/constrs_1.xdc#L16-L21)

对照 109 个固定 SystemVerilog 和 VHDL 工程配置。全部 Strict CDC 通过状态和 CLI 退出码一致，两版均报告 2,856 条 `CDC-UNDRIVEN`，建议 SDC 一致。除策略版本外，差异均来自上述四个工程。

## 本地构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3，Release 启用警告即错误。应用版本 0.96.1，Strict CDC 策略 155。

从挂载的 DMG 和解压的 TGZ 启动 Cocoa 应用，分别通过共享驱动和 Messages 搜索回归。两个包均通过 arm64 架构、应用签名、系统 Tcl、完整 Strict CDC CLI 验收和 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-register-waypoints-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-register-waypoints-packages"
```
