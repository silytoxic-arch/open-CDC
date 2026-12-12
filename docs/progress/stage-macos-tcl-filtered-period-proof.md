# 保留最大延时时钟查询中未确定的成员

基线为本地提交 `f53bef6`，OpenCDC 0.96.1、Strict CDC 策略 104。最小工程用 `PERIOD > 0` 筛选 10 ns 时钟及周期未知的黑盒时钟。读取阶段推迟数值计算，建域后过滤却把无法判断的成员按不匹配处理。基线据此将 10 ns 写入最大延时，并把 A 到 B 的关系从未知改成了异步。

策略 105 分别保存已选中和可能选中的时钟对象，并在嵌套查询和生成时钟展开时传递这一信息。如果仍有可能选中的成员，最大延时保持待解析，报告源位置和端点并继续检查原来的跨域路径。后续条件可以按已知属性排除不确定的时钟，已选中的同一对象也可以消除重复查询带来的不确定性。周期最小值和最大值遵循 Vivado 的数值集合语义。[AMD UG835 get_property](https://docs.amd.com/r/2022.2-English/ug835-vivado-tcl-commands/get_property)

## 复现和回归

- 最小工程覆盖最小值、最大值及嵌套查询。待解析限值生成 `CON-TIMING-UNRESOLVED-LIMIT`，A 到 B 的关系保持未知。
- 过滤可以直接按名称排除未知成员，也可以由外层查询排除。两种情况均可继续应用已确认的 10 ns 限值。
- 7 ns 主时钟是否选中尚不确定时，其 14 ns 派生时钟同样只能作为可能成员。外层查询明确排除该时钟后可得到 10 ns。同一主时钟被另一条查询明确选中时，合并集合可取得 7 ns 最小值。
- Taxi 和 Corundum 使用前一阶段已固定的上游文件、原始约束、器件和 PCIe 配置。仅在工程副本最后加入查询片段，选择板级时钟与周期未知的 GT 接收时钟。片段分别测试单独按周期筛选，以及追加按名称排除 GT 时钟后的筛选。两条限值均以同一已声明时钟作起止端，用于观察报告中的数值和解析状态。[原始工程配置](stage-macos-pcie-user-clock-config.md)

| 工程 | 板级时钟 | 只按周期筛选 | 明确排除 GT 时钟 | CDC 路径 |
| --- | --- | --- | --- | --- |
| Taxi ADM PCIE 9V3 | `clk_300mhz` | 3.333 ns → 待解析 | 3.333 ns | 603 |
| Corundum ZCU106 | `clk_125mhz` | 8 ns → 待解析 | 8 ns | 215 |

两个工程的 CDC 报告逐项一致。Strict CDC 仍报告原有阻断项，Taxi 和 Corundum 的退出码分别为 5 和 3。

对比固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置。诊断、时钟分析、CDC 报告、严格验收判定和建议 SDC 与策略 104 基线一致。

## 本地构建与安装包

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，931 项 CTest 全部通过。在只读挂载的 DMG 中用 CLI 和原生 Cocoa GUI 复验四个用例，核对 arm64 程序、应用本地签名、安装文档及两个包的 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-filter-proof-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-filter-proof-packages"
```
