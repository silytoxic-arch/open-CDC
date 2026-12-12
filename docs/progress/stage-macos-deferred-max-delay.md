# 依赖时钟周期的最大延时

基线为本地提交 `d15548f`，OpenCDC 0.96.1、Strict CDC 策略 48。两个最小用例分别为时钟级和寄存器级 `set_max_delay` 从一个不存在的时钟获取周期。基线接受其数值占位符，把跨域关系标为异步，并对双级同步器用例给出严格验收通过。

策略 49 保留约束端点，并在时钟来源和周期确定后求值。周期查询支持单一值、最小值和最大值。延后求值处理纯数值运算及已有的数学函数，最多保留 64 个表达式节点。依赖待解析条件的 Tcl 控制流仍按原有规则报告诊断。缺失、歧义、名义周期以及得不到有限结果的限值触发 `CON-TIMING-UNRESOLVED-LIMIT`。时钟级和寄存器级例外均保持未生效。SDC 建议保留这些约束涉及的时钟关系，避免为同一范围建议异步组。

两个最小用例现在均报告一条关系未知的跨域路径，并阻断严格验收。已知端点的有效例外继续生效，包括通过查询捕获时钟周期、列表及数学运算求出的限值。回归也覆盖部分时钟缺失、多个周期未聚合和除零结果。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，914/914 项 CTest 通过。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。DMG 的 ad hoc 签名和原生 Cocoa GUI 通过验证。两个包内 CLI 对七个回归配置的报告和退出码一致。Cam2DVI 默认 60 Hz 整板结果与基线一致，仍解析 20 个时钟和 7,006 个寄存器。
- 比对 109 个固定版本的真实工程配置，严格验收的通过或阻断判定一致。106 个配置的分析字段一致。三个工程保留了原路径数量，并将缺少周期依据的路径标为关系未知。

| 工程 | 跨域路径总数 | 恢复为关系未知 |
| --- | ---: | ---: |
| Corundum ZCU106 PCIe | 219 | 123 |
| Taxi ADM_PCIE_9V3 | 603 | 288 |
| Taxi KC705 RGMII | 76 | 13 |

三个工程的变化来自厂商 IP 输出缺少可用周期。Corundum 的 `pcie_user_clk` 和 GT 用户时钟、Taxi ADM_PCIE_9V3 的 PCIe 用户时钟和 GT 通道时钟，以及 Taxi KC705 的 `sgmii_txuserclk2` 在时钟报告中均显示未知周期。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/deferred-max-delay-packages"
```
