# 时钟组声明验证

基线为本地提交 `e5492b6`，OpenCDC 0.96.1、Strict CDC 策略 53。复现工程将 A 写入两个组，B 写入第二组。基线报告重叠警告，随后按照首次命中的组将 A 与 B 归为互斥，隐藏两条跨域路径。另一个案例使用 `-allow_paths`，基线静默忽略该选项并通过严格验收。该历史选项用于保留路径。 [OpenSTA SDC 实现](https://github.com/The-OpenROAD-Project/OpenSTA/blob/master/sdc/Sdc.tcl)

策略 54 用同一批解析后的成员核对重叠并计算时钟关系。每个重叠时钟报告一次，导致重叠的声明停止生效。其他声明、生成关系和普通路径例外继续参与分析。含 `-allow_paths` 的声明也会停止生效并生成未支持的选项诊断。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，918 项 CTest 全部通过。直接名称和过滤集合的重叠案例从零路径变为两条未知跨域路径。通配符重复命中时，每个重叠时钟各报告一次。只在单个组内重复命名仍可通过。无效声明旁边的独立异步组仍能为两条路径确定异步关系。生成时钟的重叠组被拒绝后，结构上已知的同步关系仍然可用。
- 对比 SystemVerilog 与 VHDL 工程语料的 109 个固定配置。时钟模型、CDC 结果和验收判定一致。DE2-115 和 SNES MiSTer 的诊断顺序变化，诊断内容和数量一致。未驱动依赖诊断共 2,857 条。
- arm64 DMG 和 tar.gz 均通过 SHA-256 校验，DMG 的 ad hoc 签名和 Cocoa 应用通过验证。两个包内 CLI 对六个正反例生成相同报告。Gowin Cam2DVI 默认 60 Hz 整板报告与基线一致，共解析 20 个时钟和 7,006 个寄存器。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/clock-group-validation-packages"
```
