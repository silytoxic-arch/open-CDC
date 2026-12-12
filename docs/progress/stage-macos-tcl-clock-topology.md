# 使用时钟模型解析 Tcl 端点查询

基线为本地提交 `33b66bb`，OpenCDC 0.96.1、Strict CDC 策略 100。真实 PCIe、Ethernet 和 PTP 工程中的时序脚本通过寄存器查询时钟。部分连接经过厂商时钟原语，约束读取阶段的简单连接追踪无法找到对应声明。最小复现的 BUFR 输出在最终时钟分析中已有 40 ns 周期，基线仍跳过依赖该输出的 Tcl 分支并报告异步输出。

策略 101 在直接连接查询需要更多信息时，复用最终时钟分析使用的连接追踪和周期验证。结果在已有时钟声明有效期间复用，新增或替换声明会使探查结果失效。Tcl 只采用能够确定唯一物理源、周期已验证的已声明时钟或厂商派生时钟。索引和遍历返回的对象在后续约束分析中同时核对名称和物理源。

## 本地 macOS 验证

- BUFR 复现中 Tcl 找到分频时钟，通过索引应用预期例外，最大延时从选定对象读取为 40 ns。严格验收由基线返回 5 改为返回 0。
- 在查询前后分别声明时钟，验证声明变化会刷新探查。后来在独立的物理源上声明同名时钟时，已保存的 Tcl 对象保留原先的物理身份，严格验收保留输出跨域。普通 RTL 分频在缺少周期证明时仍留下待解析诊断。
- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，931 项 CTest 全部通过。
- DMG 只读挂载后在包内 CLI 与原生 Cocoa GUI 复核三个用例。确认两个包携带 arm64 CLI 和应用，校验应用的本地 ad hoc 签名、包内文档及 SHA-256。

## 真实工程差异

固定 SystemVerilog 和 VHDL 语料的 109 个工程配置完成对比。全部配置的 Strict CDC 通过与阻断判定与策略 100 基线一致。下列五个工程的最大延时可解析数从 23 项增至 266 项。

| 工程 | 路径总数 | 数值已解析的最大延时（基线 → 当前） | 未知时钟关系的路径（基线 → 当前） |
| --- | ---: | ---: | ---: |
| Arty Ethernet | 27 | 12 → 22 | 11 → 0 |
| Taxi ADM PCIE 9V3 | 603 | 0 → 118 | 430 → 312 |
| Corundum ZCU106 | 215 | 0 → 48 | 179 → 129 |
| Nexys Video | 16 | 6 → 25 | 7 → 0 |
| Taxi KC705 RGMII | 76 | 5 → 53 | 47 → 17 |

五个工程中识别到的跨域路径集合一致。Corundum 与 Taxi KC705 的部分分支已能生成约束，但数值仍依赖其他未解析的时钟，报告保留待解析最大延时诊断。Arty Ethernet 在剩余覆盖检查下恢复一条建议时钟组。Nexys Video 的建议保留复核说明。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-topology-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-topology-packages"
```
