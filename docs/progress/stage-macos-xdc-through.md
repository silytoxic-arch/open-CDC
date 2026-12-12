# macOS Vivado 路径经过点

基线 `b11bae0` 能解析 ADI AD9084 VCU118 原始 XDC 中网络选择的正则，但跳过了整条 `set_false_path -through` 声明。用固定提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f` 的原表达式和最小 RTL 复现。基线在 `top.selected` 上没有时序例外。[ADI 原始 XDC](https://github.com/analogdevicesinc/hdl/blob/c9a501d87a420d2e28aa9d931557bdb4122f3c4f/projects/ad9084_ebz/vcu118/timing_constr.xdc#L111-L112)

macOS 的 Vivado 模式以物理网络位或层次引脚位表示经过点。单个集合中的成员是候选替代项。多个 `-through` 必须按声明顺序跨过不同的路径位置，并与已经支持的起点、终点以及 setup 和 hold 条件同时成立。分析从捕获点沿组合依赖和层次别名反向追踪。若同一个发射位有分支绕开选定位置，该依赖仍保留待审查。经过点只影响匹配的依赖，时钟对仍可显示为未知，严格验收继续检查同步结构。[AMD Vivado 约束指南](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/False-Paths)

空集合、缺失值和无法绑定到物理位的对象会产生诊断。单元及寄存器叶引脚、边沿限定的经过点以及 `set_max_delay -through` 仍需要进一步建模。同一源位的多个并行分支若各自由不同的经过点声明覆盖，本实现保留审查状态，直到至少一个适用声明能覆盖该检查的全部分支。真实整板设计和最终布局布线仍需要独立验证。

## 专项验证

专项 CLI 用例使用 ADI 原表达式，覆盖命中路径、顺序及逆序、错误发射时钟、层次引脚、只约束输出端口、分开的 setup 与 hold、仅 setup、空集合和无效对象。确认同源旁路依然报告，输出时钟审查只排除已覆盖的依赖。`assume_sync` 场景只恢复经过有序约束的路径，严格验收仍记录该项目策略。

定向 CTest 97 项通过，完整 CTest 992 项通过。原生 Cocoa 的 ADI 用例仍报告两条未知关系的旁路、两条需要同步结构的已约束路径，以及一条未被覆盖的输出跨域。

Digilent 固定提交 `0362ce72d39eebc400fdabacff706ee7fa8ad564` 的同步器示例保留七条跨域。三条复位相关跨域和 `SyncBase` 的一条输入跨域依据原 XDC 标记为异步。两条握手跨域继续显示为未知，另有一条沿用原最大延时依据。用户仍可看到尚未支持的寄存器叶引脚选择。更新的 macOS 语料断言也验证了相机工程中两个未找到经过点的原始例外，66 条跨域保持一致。[Digilent 原始 XDC](https://github.com/Digilent/vivado-library/blob/0362ce72d39eebc400fdabacff706ee7fa8ad564/module/synchronizers/example/top.xdc)

对照 109 个固定的 SystemVerilog 和 VHDL 工程配置，所有验收通过或失败的状态及 CLI 退出码一致，`CDC-UNDRIVEN` 均为 2,856 条，建议 SDC 一致。除 Digilent 同步器示例之外，其余六个变化集中在诊断及对应验收计数。MIPI CSI-2、Nexys A7 和 USB2Device 报告更具体的未支持对象。两个 Microwatt 配置显示未支持的网络属性筛选，OV13850 相机显示实际未命中的经过点。

## 本地构建

在 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3 上构建 Release，启用警告即错误。应用版本 0.96.1，Strict CDC 策略 154。

在挂载的 DMG 和解压的 TGZ 分别验证 arm64 程序、应用签名、系统 Tcl 链接、原生界面和完整 CLI Strict CDC 流程。两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --no-tests=error --output-on-failure --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/xdc-through-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/xdc-through-packages"
```
