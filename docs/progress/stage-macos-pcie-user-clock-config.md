# 从 Vivado PCIe IP 配置读取用户时钟

基线为本地提交 `039bd56`，OpenCDC 0.96.1、Strict CDC 策略 102。Taxi 和 Corundum 的板级工程均在 RTL 中连接了 PCIe IP 的 `user_clk`。基线识别了该时钟域，但报告中缺少可供 XDC 查询的周期。

策略 103 新增项目字段 `vivadoIpClockConfigs`。导入器按准确的 IP 类型和模块名读取声明式 `create_ip`、`set_property`，并将明确配置的 `user_clk` 周期绑定到同一黑盒实例驱动的标量信号。62.5、125、250 MHz 分别对应 16、8、4 ns。现有 `create_clock` 优先。分析仍保留黑盒覆盖诊断，周期信息本身无法证明参考时钟与用户时钟之间的相位关系或 IP 内部的 CDC 安全性。[AMD PG213 时钟与复位接口](https://docs.amd.com/r/en-US/pg213-pcie4-ultrascale-plus/Clock-and-Reset-Interface)

## 固定工程与复现

| 工程 | 上游提交和仓库许可证 | 目标器件 | 顶层 |
| --- | --- | --- | --- |
| Taxi ADM PCIE 9V3 | `cc70b270b910d369ab1ad7b3855e76399fd461f1`，[CERN-OHL-S-2.0](https://github.com/fpganinja/taxi/blob/cc70b270b910d369ab1ad7b3855e76399fd461f1/LICENSE) | `xcvu3p-ffvc1517-2-i` | `fpga` |
| Corundum ZCU106 | `1ca0151b97af85aa5dd306d74b6bcec65904d2ce`，[BSD-2-Clause](https://github.com/corundum/corundum/blob/1ca0151b97af85aa5dd306d74b6bcec65904d2ce/LICENSE) | `xczu7ev-ffvc1156-2-e` | `fpga` |

Taxi 使用 `src/cndm/board/ADM_PCIE_9V3/fpga/ip/pcie4_uscale_plus_0.tcl`，其顶层 RTL 文件另有 MIT SPDX 标识。Corundum 使用 `fpga/mqnic/ZCU106/fpga_pcie/ip/pcie4_uscale_plus_0.tcl`。两个脚本都声明 `xilinx.com:ip:pcie4_uscale_plus`，并将 `CONFIG.axisten_freq` 设为 250 MHz。实验只在工程副本上补充脚本路径。原有 HDL 和约束继续使用语料配置中的文件及加载顺序，包含板级 XDC 和对应组件的约束 Tcl。

| 工程 | `fpga.pcie_user_clk` | 已解析的最大延时 | CDC 路径 | Strict CDC 退出码 |
| --- | --- | --- | --- | --- |
| Taxi | 未知 → 4 ns | 118 → 270 | 603 → 603 | 5 → 5 |
| Corundum | 未知 → 4 ns | 48 → 108 | 215 → 215 | 3 → 3 |

两组 CDC 路径的指纹及起止时钟都一致。重新应用原有 FIFO 和 PTP 约束后，Taxi 有 101 条路径从待复核转为安全，11 条转为潜在风险，160 条的时钟关系从未知转为异步。Corundum 对应为 37、16、65 条。两个工程仍有 Strict CDC 阻断项。

## 验证

定向回归验证了配置周期可用于 XDC 的 `PERIOD` 过滤并解析最大延时，`create_clock` 的 6 ns 声明也可覆盖导入的 4 ns。无效频率、重复配置、动态 Tcl 和多个输出连接到同一根线时均有诊断，相关异步输出仍出现在报告中。

对比了固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置。诊断、时钟和 CDC 报告、Strict CDC 判定以及建议 SDC 均与策略 102 基线一致。两次运行各有 2,856 条 `CDC-UNDRIVEN` 诊断。

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，931 项 CTest 全部通过。安装包验证使用只读挂载的 DMG 运行包内 CLI 和原生 Cocoa GUI，并核对两个包的文档、arm64 二进制、应用签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/pcie-user-clock-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/pcie-user-clock-packages"
```
