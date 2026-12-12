# 展开 VHDL 泛型包和形式包

本阶段以本地提交 `fe38c15` 为基线，版本为 OpenCDC 0.96.1。旧版在包实例中把类型实参当作值计算，并跳过函数实参，最小用例无法完成 CDC 分析。新版让库级和局部包实例使用同一套泛型绑定逻辑。实参在实例声明作用域求值，类型、默认值、声明和包体使用模板自己的作用域与逻辑库。最小用例报告 `top.src` 到 `top.q` 的跨域路径。

实体、组件和泛型包可传递一个包实例。形式包的 `generic map (<>)` 检查模板身份，显式映射和 `generic map (default)` 还检查值、子类型约束及子程序和包身份。同名包实例依实际声明分别展开。类型范围不匹配、错误模板、错误函数和重复关联会产生诊断。内部块的泛型绑定及配置中的增量包实参仍受现有支持范围限制。Strict CDC 使用策略版本 4。作用域及匹配规则参考 [IEEE Std 1076-2008 第 4.9、6.5.5 和 6.5.7.2 节](https://faculty-web.msoe.edu/johnsontimoj/Common/FILES/VHDL_2008.pdf)。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，包括 Qt 和安装树。定向用例覆盖跨库作用域、包体和延迟常量、包实例身份、子类型范围、泛型包嵌套及配置绑定。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。保留未改动的 `olo_base_fifo_async`、原 SDC/Tcl 和读取侧测试顶层 `fixture`。1 位和 8 位捕获单元各自取得局部包实例中的数据类型及恒等函数。旧版无法完成分析，新版与直接传递对照均报告 9 条 CDC 路径。去除泛型标注后 IR 逐字节一致，层级、时钟、CDC、RTL、验收和诊断在统一源路径后逐项一致。
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。时钟、CDC 路径和验收结论逐项一致，`CDC-UNDRIVEN` 均为 2,860 条。4 个配置的诊断仅有排序差异。
- 挂载 arm64 DMG 后用原生 Qt 和 CLI 验证 19 个定向用例，并复核 Open Logic、Cam2DVI 和 Template_MiSTer。DMG 与归档包的定向报告在去除运行时间字段后逐项一致。应用采用本地 ad hoc 签名，DMG 和归档包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-generic-packages-packages"
```
