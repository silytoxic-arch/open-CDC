# 绑定 VHDL 实体和组件的泛型子程序

本阶段以本地提交 `d3a67fe` 为基线，版本为 OpenCDC 0.96.1。旧版将泛型函数标为未支持，调用处随后报未声明，最小用例中 CDC 分析无法运行。新版按形参与结果的基本类型以及各形参的类别和模式匹配函数或过程。泛型调用使用接口的参数名与默认值，并执行实参子程序，使用实参子程序的子类型。同一实体绑定不同实现时按实现身份展开。

支持显式名称、有签名的名称和别名、命名默认项、`<>` 默认项、受支持的预定义运算符、组件同名绑定以及配置规格的主映射。签名不匹配、实参缺失以及将 impure 函数传给 pure 接口均报错。跨实例引用运行时存储、属性实参、重载的泛型形参名以及增量子程序实参继续产生 Strict CDC 阻断。泛型包实例化沿用现有能力。Strict CDC 使用策略版本 4。子程序匹配和调用规则参考 [IEEE Std 1076-2008 第 4.10、6.5.4 与 6.5.6.2 节](https://faculty-web.msoe.edu/johnsontimoj/Common/FILES/VHDL_2008.pdf)。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，包括 Qt 和安装树。定向覆盖包括命名及默认参数、过程输出、同名实现的独立展开和跨实例存储诊断。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。保留未改动的 `olo_base_fifo_async`、原 SDC/Tcl 和读取侧测试顶层 `fixture`。测试将 1 位和 8 位捕获单元的直接数据传递改为通过泛型函数 `TRANSFORM` 传递。旧版无法完成分析，新版和直接传递对照均报告 9 条 CDC 路径。两者的 IR 在去除泛型标注后逐字节一致，层级、时钟、CDC、RTL、验收和诊断在统一源路径后逐项一致。
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。时钟、CDC 路径和验收结论逐项一致，`CDC-UNDRIVEN` 均为 2,860 条。5 个配置的诊断仅有排序差异。
- 挂载 arm64 DMG 后用原生 Qt 和 CLI 验证 16 个定向用例，并复核 Open Logic、Cam2DVI 和 Template_MiSTer。DMG 与归档包的定向报告在去除运行时间字段后逐项一致。应用采用本地 ad hoc 签名，DMG 和归档包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-generic-subprograms-packages"
```
