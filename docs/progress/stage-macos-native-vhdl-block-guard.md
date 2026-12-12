# 展开 VHDL 块的 GUARD 信号

本阶段以本地提交 `dd99056` 为基线，构建版本为 OpenCDC 0.96.1。旧版跳过带保护条件的整个块。两时钟最小用例中，块内接收寄存器和跨域依赖没有进入报告。新版在外围作用域计算布尔条件，在块内声明只读的 `GUARD`。嵌套块可在自身条件中引用外围的 `GUARD`，其内部语句使用自己的 `GUARD`。定向用例恢复了 `top.src` 到 `top.q` 的跨域路径。

对普通信号使用 `guarded` 的并发赋值由当前可见的布尔 `GUARD` 控制。旧版在显式声明 `GUARD` 的选赋值用例中漏掉了保持行为。新版将动态使能下的保持展开为锁存器，把 `top.held` 到 `top.q` 的连接列入缺少时钟域的跳过项，Strict CDC 返回 `excluded-sources`。恒真条件保留正常传递，恒假条件下无该跨域路径。

本机模型对 `bus`、`register` 保护信号及 `disconnect` 规范报告缺少驱动断开语义。事件型保护条件也有独立的未支持诊断。没有可见布尔信号的保护赋值、非布尔块条件以及写入隐式 `GUARD` 都会报分析错误。验收策略版本为 4。作用域、并发赋值和隐式信号更新规则参考 [IEEE Std 1076-2008 第 11.2、11.6 和 14.7.4 节](https://faculty-web.msoe.edu/johnsontimoj/Common/FILES/VHDL_2008.pdf)。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，包括 Qt 和安装树。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。保留原始 `olo_base_fifo_async`、SDC/Tcl 及两种捕获宽度。隐式 `GUARD` 依据 FIFO 数据位控制两条捕获路径。旧版报告 7 条跨域路径，新版与显式布尔信号对照均报告 9 条。统一测试顶层的源位置后，层级、时钟、CDC、RTL、诊断和验收逐项一致。
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。时钟、CDC 路径和验收结论逐项一致，`CDC-UNDRIVEN` 均为 2,860 条。6 个配置的诊断仅发生排序变化。
- 挂载 arm64 DMG 后，用原生 Qt 和 CLI 验证 10 个定向用例，并复核 Open Logic、Cam2DVI 与 Template_MiSTer。DMG 和归档包中的 CLI 报告在去除运行时间字段后逐项一致。应用通过本地 ad hoc 签名检查，DMG 和归档包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-block-guard-packages"
```
