# 应用 VHDL 增量绑定

本阶段以本地提交 `f5502a1` 为基线，版本为 OpenCDC 0.96.1。旧版遇到增量绑定时报告未支持的 RTL，并跳过该实例。新版先解析主绑定，再应用配置声明中的增量映射。泛型实参及端口选择器分别在各自映射的作用域中求值。增量泛型可以替换整个值或选定部分，`open` 取实体默认值。增量端口映射可补接此前未关联或为 `open` 的部分。

对已连接端口的重接会报告增量映射和主映射的位置。重复关联、无主绑定以及改变主绑定所选实体、架构或配置均报错。增量子程序及包实参仍触发 Strict CDC 阻断。端口切片需要可确定的端口范围。Strict CDC 使用策略版本 4。增量绑定规则参考 [IEEE Std 1076-2008 第 7.3.2.1 节](https://faculty-web.msoe.edu/johnsontimoj/Common/FILES/VHDL_2008.pdf)。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，包括 Qt 和安装树。定向用例验证整值及切片替换、隐式同名映射、未约束向量、`open` 默认值、同一绑定目标重复声明和双来源诊断。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。测试顶层 `work.fifo_selected` 使用未改动的 `olo_base_fifo_async` 和原 profile 的 SDC/Tcl。主绑定的深度为 8，读数据低四位为 `open`。增量绑定将深度改为 16 并接上低四位。旧版分析了 0 条 CDC 路径。新版报告 9 条路径，IR 与直接实例化逐字节一致，层级、时钟、CDC、RTL、验收和诊断在统一源文件路径后逐项一致。
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。时钟、CDC 路径和验收结论逐项一致，`CDC-UNDRIVEN` 均为 2,860 条。6 个配置的诊断仅有排序差异。
- 挂载 arm64 DMG 后用原生 Qt 和 CLI 验证 16 个定向用例，并复核 Open Logic、Cam2DVI 和 Template_MiSTer。DMG 与归档包的定向报告在去除运行时间字段后逐项一致。应用采用本地 ad hoc 签名，DMG 和归档包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-incremental-binding-packages"
```
