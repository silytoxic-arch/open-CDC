# 展开 VHDL 块的泛型接口

本阶段以本地提交 `f2d988f` 为基线，构建版本为 OpenCDC 0.96.1。最小用例中，旧版在读取块的函数泛型实参时以 SIGSEGV 退出。新版通过已有的泛型绑定逻辑处理块的常量、类型、子程序和包实参。显式实参在外围作用域解析，块泛型的默认值可引用先前绑定的泛型。块内声明和并发语句使用绑定结果。

定向用例将外围同名常量、显式 `open` 所采用的默认值、逐位关联的向量、函数命名参数和形式包用于一个跨域捕获块。启用时报告 `top.src` 到 `top.capture.stage` 的路径。替换常量实参后，生成分支关闭，Strict CDC 通过且无 CDC 路径。缺少必需实参、重复关联、运行期信号实参和未知形式参数均返回分析错误。重复关联报告两处源位置。

块端口映射和带保护条件的信号驱动仍超出本阶段支持范围。Strict CDC 继续使用策略版本 4。块头部的作用域规则参考 [IEEE Std 1076-2008 第 11.2 节](https://faculty-web.msoe.edu/johnsontimoj/Common/FILES/VHDL_2008.pdf)。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，包括 Qt 和安装树。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。保留原始 `olo_base_fifo_async`、SDC/Tcl 和读取侧顶层 `fixture`，分别把限制为 1 位和 8 位的子类型通过两个块头部传给捕获逻辑。旧版产生 4 条分析错误，新版报告 9 条 CDC 路径。与块内直接声明子类型的对照相比，IR 逐字节一致。统一测试源路径后，层级、时钟、CDC、RTL、验收和诊断逐项一致。
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。时钟、CDC 路径和验收结论逐项一致，`CDC-UNDRIVEN` 均为 2,860 条。3 个配置的诊断仅有排序差异。
- 挂载 arm64 DMG，用原生 Qt 和 CLI 验证 6 个定向用例。DMG 和归档包中的 CLI 报告在去除运行时间字段后逐项一致。安装包复核了 Open Logic、Cam2DVI 和 Template_MiSTer。应用通过 ad hoc 签名检查，DMG 和归档包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-block-generics-packages"
```
