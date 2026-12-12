# macOS 共用黑盒信号的驱动归因

没有已知驱动的 Verilog 信号位同时连接多个方向未知的黑盒实例时，OpenCDC 保留该信号及其 CDC 覆盖缺口。共用位的驱动实例标记为无法确认。仅一个实例连接的相邻位继续独立归因。聚合记录可以同时包含已确认的驱动和证据不完整标记。

如果共用位用作时钟，分析保留按信号建立的时钟域，并在 Messages 和报告中说明无法确认驱动实例。有明确 SDC 时钟声明时，保留该声明。仅依赖未确认驱动实例的 PCIe 配置周期不参与推断。原有严格验收门禁继续报告黑盒覆盖缺口。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，Release 构建启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests 'Shared black-box connections do not prove a driving instance'
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
opencdc analyze "$project" --require-clean --quiet --json "$json" --html "$html"
```

- 基线回归有 10 项断言失败。修复后，两种实例声明顺序均通过，共 68 项断言。覆盖共享总线的中间位和独占的相邻位、同实例重复连接、信号别名、整条总线、定时输出及推断和声明的黑盒时钟。
- 在 CLI 共用 PCIe 时钟的验证用例中，基线推断出 4 ns 周期，并据此启用了会掩盖输出跨域的条件时序例外。修复后，PCIe 时钟域保留，周期显示未知，报告保留一条输出跨域。
- 对比由 23 个本地源文件组成的 MultiBoot 工程。312 条跳过的存储连接及其目的端完全保留，其中 86 条来自黑盒。50 条共用来源的连接改为驱动未确认，其中 16 条来自两组总线。其余 36 条的实例、源码位置和 HTML 连接链接逐条核对通过。时钟、约束、CDC 路径、诊断、RTL 和严格验收结果均与基线一致，严格验收返回 5。
- 本机桌面会话串行通过全部 1,101 项 CTest，用时 64.79 秒。测试结束后进程数为 0。
