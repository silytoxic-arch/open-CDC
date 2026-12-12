# 无驱动依赖诊断排序

基线为本地提交 `34afc08`，版本为 OpenCDC 0.96.1。复查多轮工程语料的排序差异时，在 BrianHG DDR3 DECA、C64 MiSTer 和 taxi ADM-PCIE-9V3 中复现了 `CDC-UNDRIVEN` 的顺序变化。基线使用展开阶段分配的实例和网络编号遍历诊断。缩减工程中两个实例共享源码声明，旧版先报告先实例化的 `z_leaf`，现按名称先报告 `a_leaf`。

按诊断的文件、行、列及消息排序。消息包含完整信号名称和示例位。排序发生在同一批无驱动诊断生成后，终端、JSON、HTML 和界面读取同一顺序。Strict CDC 保持策略 24。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**872/872 项 CTest** 通过。新增回归检查同一声明下的两个实例，既有回归继续覆盖源码位置、示例位及严格报告的跳转链接。
- BrianHG DDR3 DECA GFX HWREGS、C64 MiSTer 和 taxi ADM-PCIE-9V3 各重复分析三次。每个基线工程都出现三个不同顺序，候选版各只出现一个顺序。候选版各次运行的 JSON 诊断数组及 HTML 诊断表分别一致，诊断条目与对应基线逐项相同。
- 比较了 **109 个工程配置**。33 个配置的无驱动警告重新排序。按新规则排列基线的这类警告后，两版的诊断、RTL、展开数据、时钟模型、CDC 路径、汇总和验收结果逐项一致，均报告 2,860 条 `CDC-UNDRIVEN`。
- arm64 DMG 和 tar.gz 均通过 SHA-256 校验。DMG 应用通过本地临时签名校验。包内 CLI 与原生 Cocoa 应用在四个正反用例给出一致的验收结果。MiSTVGA 与 Cam2DVI 默认 60 Hz 配置的建域、路径及验收结论与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/diagnostic-order-packages"
```
