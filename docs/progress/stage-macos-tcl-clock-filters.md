# 在 Tcl 端点过滤中使用已验证的时钟属性

基线为本地提交 `e477bbc`，OpenCDC 0.96.1、Strict CDC 策略 101。BUFR 复现中，最终时钟分析已得到 40 ns 的分频周期。加上 `get_clocks -of_objects -filter` 后，Tcl 仍无法判断成员，相关例外没有应用。测得基线返回 5。

策略 102 在使用时钟拓扑确认成员时，取得同一模型提供的周期、名称、派生状态和可确定的主时钟。过滤结果可以是已确认的空集合。缺少确定结果所需的属性时保留待解析诊断。生成 XCI 模型时记录来源，只有来自构建中实际生成文件的已验证模型进入该路径。不透明输出的 RTL 属性单独出现时仍无法证明 Tcl 集合成员。可以证明同一物理时钟源的输出引脚别名沿用该源的属性。

## 本地验证

- BUFR 的 40 ns 周期满足正例过滤，Tcl 应用输出例外并通过严格验收。筛选条件排除该时钟时，集合为空且异步输出保留在报告中。
- OSCG 复现从原语输出引脚选择 100 ns 时钟，并通过遍历取得最大延时。缺少主时钟属性时保持待解析。普通 RTL 中带周期属性的不透明源仍留下待解析诊断。
- 单元回归覆盖从实际生成的 Transceivers Wizard XCI 模型读取源时钟属性并生成 3.2 ns 最大延时。

## 固定 SURF 工程

使用 SURF 提交 `f0b5e3a7b5ab191be1cb5f4453e418299181c9d8` 的上游文件，许可证见其 `LICENSE.txt`。工程顶层为 `Pgp3GthUs`，原有约束为本地语料生成的 `pgp3_core.sdc`。活动配置为 `protocols/pgp/pgp3/gthUs+/ip/Pgp3GthUsIp10G/Pgp3GthUsIp10G.xci`，其中设备为 `xcku15p-ffva1156-2`。复现实验在工程副本上附加查询，通过发送源时钟输出引脚过滤 3.1 至 3.3 ns 的时钟，并按选定对象取得周期。原始工程仍用于语料对比。

基线在附加约束的 Tcl 条件中记录两条待解析诊断。策略 102 从配置模型取得 3.2 ns 的源时钟周期，最大延时记录为已解析。该工程的其他 CDC 阻断项仍可见。

追加约束如下，与原有语料约束按顺序加载。

```tcl
set pins [get_pins -hierarchical -filter {REF_PIN_NAME == gtwiz_userclk_tx_srcclk_out}]
set clocks [get_clocks -of_objects $pins -filter {PERIOD >= 3.1 && PERIOD <= 3.3}]
if {[llength $clocks] == 1} {
    set selected [lindex $clocks 0]
    set_max_delay -datapath_only [get_property PERIOD $selected] -from $selected -to [get_clocks axil]
}
```

## 构建与安装包

固定 SystemVerilog 和 VHDL 语料的 109 个原始配置完成对比。诊断、时钟分析、CDC、严格验收判定和建议 SDC 与策略 101 基线一致。

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，931 项 CTest 全部通过。只读挂载 DMG 后用包内 CLI 与原生 Cocoa GUI 校验五个正反例。两个包的文档、arm64 二进制、本地 ad hoc 应用签名及 SHA-256 已核对。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-clock-filters-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-clock-filters-packages"
```
