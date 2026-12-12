# 固定目标上的时钟声明

基线为本地提交 `8874c85`，OpenCDC 0.96.1、Strict CDC 策略 58。将 `create_generated_clock` 应用于接恒零使能的与门或接恒一使能的或门时，旧版仍把下游寄存器标记为同步采样。最小工程中的寄存器只能由异步复位改变，旧版报告把它和主时钟寄存器归为同步，显示零条跨域路径并通过严格验收。

策略 59 检查 `create_clock` 和 `create_generated_clock` 的物理目标。若 RTL 可以证明目标固定为 0 或 1，报告保留声明及来源位置，目标按停止时钟处理。相应寄存器的同步连接被排除，仍对有效异步控制做覆盖核对。单个声明命中固定和活动目标时，活动目标仍可使用声明波形。全部目标固定的声明无法提供有效周期、Tcl 比较值、I/O 延时参考边沿或下游生成时钟的参考波形。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，921 项 CTest 全部通过。六个最小配置覆盖生成时钟的固定高电平、主时钟声明的固定低电平、混合目标、下游生成时钟、输出时延和恒定使能直通。五种固定目标配置恢复异步复位的覆盖阻断。直通案例通过严格验收。混合案例保留活动目标的波形和时钟归属。
- 对比 SystemVerilog 与 VHDL 语料的 109 个固定配置，分析诊断、时钟模型、跨域报告、严格验收判定和建议 SDC 均一致。报告中的严格验收策略编号更新为 59。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。两个包内的 CLI 为六个案例生成相同报告。DMG 的 ad hoc 签名及 Cocoa 应用通过验证。Gowin Cam2DVI 默认 60 Hz 整板保留 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/stopped-declared-packages"
```
