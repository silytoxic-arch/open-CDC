# macOS 周期冲突的时序审查

以本地提交 `6801738` 和 Strict CDC 策略 238 为基线。旧版会报告 `CON-REGISTER-CLOCK-PERIOD`，时序查询仍可读取同一个周期作为已验证值。在最小设计中，20 ns 输入时钟驱动寄存器分频，并在分频输出上声明 20 ns。旧版把匹配该周期的虚拟时钟 I/O 当作同步接口。由该寄存器输出声明的生成时钟也可以借用主时钟关系并隐藏实际路径。

策略 239 将已证实的冲突纳入建域结果。报告保留原始及派生周期。已冲突的周期及依赖它的生成时钟属于待核验时序。明确的异步、互斥和路径约束按原有规则处理。Tcl 在当前声明集已能证实冲突时，延期处理 `get_property PERIOD`、Quartus `get_clock_info -period` 及基于周期的筛选和时序限值。依据真实周期完成验证的源同步接口仍适用原有判定。CDC-007 使用已验证周期来判断脉冲采样余量。

| 定向用例 | 基线 | 策略 239 |
|---|---|---|
| 20 ns 寄存器时钟匹配 20 ns 虚拟时钟 | 输入和输出均归到源同步接口 | 1 条输入 CDC 路径、1 个输出跨域 |
| 40 ns 寄存器时钟匹配 40 ns 虚拟时钟 | 源同步，退出码 0 | 源同步，退出码 0 |
| 与寄存器采样率冲突的生成时钟 | 0 条跨域路径 | 1 条未知关系跨域路径 |
| Tcl 读取冲突周期用于互斥和最大延迟 | 0 条跨域路径 | 1 条未知关系跨域路径，最大延迟待核验 |
| 40 ns 单周期脉冲与声明为 20 ns 的接收钟 | 采样判定为安全 | CDC-007 待审查 |
| 原始双路 RMII 加入基于周期的互斥条件 | 2 条测试跨域路径 | 4 条测试跨域路径 |

RMII 对照沿用 [寄存器时钟周期阶段记录](stage-macos-register-clock-period.md) 的固定 ADI 提交、原始约束、原始转换器 RTL 和重建封装。测试附加的 Tcl 根据一条原始 RX 时钟声明尝试分隔两个通道。新版保留 `launch_a → receive_b` 和 `launch_b → receive_a` 两条跨通道测试路径。原始上游文件未修改，验证范围为开放 RTL 和重建封装。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[clock],[CDC-007]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向回归通过 51 个用例及 731 条断言。完整 CTest 通过 1,041 项，用时 32.90 秒。原有边沿级联正例采用符合寄存器采样下界的 20 ns 和 40 ns 周期核对周期、边沿、主时钟及下游筛选。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置和 Cam2DVI 整板网表。排除运行时间和策略版本后，109 项完全一致。Cam2DVI 的 243 条路径中有 14 条更新了 CDC-007 的说明。两种方向各有 7 条涉及 `cmos_pclk_div2`。其异步寄存器控制已经有待核验告警，新版因此停止用该时钟的标称 11.76 ns 计算脉冲余量。这 14 条路径仍为待审查，Cam2DVI 的其他报告字段、建议 SDC 与退出码均一致。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过表中的六个定向用例，并通过 200 时钟 JSON 对照、800 时钟矩阵和后台报表导出。镜像完整性、应用签名和 SHA-256 校验通过。主程序均为 arm64，最低部署目标为 macOS 15.0。

DMG 的 SHA-256 为 `334a4ad6fa348e1da77f93a2c241779618af04760bc554c42bb646ad167fe195`。
