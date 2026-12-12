# 最大延时报告和诊断定位

基线为本地提交 `a3bc343`，OpenCDC 0.96.1、Strict CDC 策略 49。基线能够求出最大延时限值，但跨域路径只显示例外命令和源位置。Taxi ADM_PCIE_9V3 中的 288 条未解析限值诊断集中在 32 个源位置。

桌面时钟视图和 HTML 报告增加 **Max-delay limits** 表格，显示时钟或路径范围、已选端点、原约束的时间单位、限值来源和位置。双击桌面行会打开约束的源行。CLI 摘要显示解析数量，JSON 的 `clockAnalysis.constraints.maxDelayLimits` 给出逐条明细，未解析值为 `null`。已求值的 Tcl 表达式保留其数值和来源。原有路径例外标识继续用于豁免匹配。

同一源位置的未解析限值产生一条警告，包含受影响声明数和最多三个不同端点示例。表格仍保留每条声明。Strict CDC 继续使用策略 49。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，915/915 项 CTest 通过。回归检查已求值的 5 ns、字面限值 4500 ps、未解析条目、分组诊断和源行跳转。
- 对比 109 个固定工程配置。CDC 报告及 Strict CDC 通过或阻断判定一致。16 个配置增加 755 条限值记录。Corundum ZCU106、Taxi ADM_PCIE_9V3 和 Taxi KC705 的未解析限值合计 421 条，诊断按源位置汇总为 79 条。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验，DMG 的 ad hoc 签名及原生 Cocoa GUI 通过验证。两个包内 CLI 的报告一致。Cam2DVI 默认 60 Hz 整板继续解析 20 个时钟和 7,006 个寄存器，结果与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/max-delay-report-packages"
```
