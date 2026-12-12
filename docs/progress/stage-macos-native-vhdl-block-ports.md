# 展开 VHDL 块端口映射

本阶段以本地提交 `512735a` 为基线，构建版本为 OpenCDC 0.96.1。旧版接受块端口的语法，但跳过端口声明和映射。最小捕获块因块内时钟未声明而无法完成 CDC 分析。新版连接 `in`、`out`、`buffer` 和 `inout`。输入读取外层表达式或声明默认值，输出把内部驱动传到外层。已连接的双向端口复用实际信号的存储，读写沿用该信号。

块端口的类型、默认值和形式切片可引用块泛型。显式实参加载外围作用域中的信号或表达式。定向用例报告 `top.src` 到 `top.capture.nested.sample` 的 2 位路径。记录字段用例保留 `top.capture.sample.flag` 的 1 位路径。双向切片用例从 `top.src` 和 `top.bus_data[0]` 各保留一条路径，组合环路数为 0。

重复映射、缺少必需输入、输出类型不匹配、复合输出部分连接以及对只读输入的驱动都会产生分析错误。带保护条件的块和 `linkage` 端口报告 `IR-UNSUPPORTED-BLOCK`，并由 Strict CDC 阻断。验收策略版本为 4。端口关联、作用域和有效值规则参考 [IEEE Std 1076-2008 第 6.5.6.3、11.2、14.3.5 和 14.7.3.3 节](https://faculty-web.msoe.edu/johnsontimoj/Common/FILES/VHDL_2008.pdf)。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，包括 Qt 和安装树。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。保留原始 `olo_base_fifo_async`、SDC/Tcl、读取侧试验顶层 `fixture` 和 1 位及 8 位捕获实体。两个块的时钟、数据与输出改用端口映射。旧版产生 6 条分析错误。新版与直接接线对照均报告 9 条跨域路径，层级、时钟和严格验收结果一致，RTL 增加六根块端口连线。两条捕获路径分别增加一个块输入节点，路径其余字段一致。
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。时钟、CDC 路径和验收结论逐项一致，`CDC-UNDRIVEN` 均为 2,860 条。5 个配置的诊断仅发生排序变化。
- 挂载 arm64 DMG，用原生 Qt 和 CLI 验证 12 个定向用例，并复核 Open Logic、Cam2DVI 与 Template_MiSTer。DMG 和归档包中的 CLI 报告在去除运行时间字段后逐项一致。应用通过本地 ad hoc 签名检查，DMG 和归档包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-block-ports-packages"
```
