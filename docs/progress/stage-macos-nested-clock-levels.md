# 多级固定时钟电平

基线为本地提交 `14b13d8`，OpenCDC 0.96.1、Strict CDC 策略 31。缩减工程通过子模块给时钟门传入高、低常量。基线在外层与门中保留了已经停止的时钟，漏掉了由两个互补固定电平构成的时钟复用，并把异或反相后的上升沿归到了源时钟的上升沿。

策略 32 对已支持的时钟运算逐位求值，识别多级门与复用器产生的固定电平。求值遵循约束时钟边界，遇到过深的依赖或无法确定电平的环路时回到常规追踪。固定电平可截断不影响输出的分支。活动时钟保留实际捕获沿，可达的 X/Z 分支继续阻断严格验收。

## 原始 ao486 工程

使用 MiSTer-devel/ao486_MiSTer 固定提交 `628ddbcb101f836812981b06367b5080161fad4f` 的 `ao486.qpf`。原始 `ao486.sv:439` 将 `VGA_SCALER` 接高。该信号在 `sys/sys_top.v:295` 使 `vga_fb` 固定为 1。HDMI 的 `cyclonev_clkselect` 在 1266–1267 行只可选择 `hdmi_clk_out`。

逐路径对照确认，16 个寄存器仅移除了不可达的 emu 视频 PLL 时钟，已归域寄存器仍为 4,437 个。删除的 14 条路径均指向不可达的 emu 视频 PLL 时钟。保留的四条 `cfg` 路径失去虚假的混合时钟判定，三条移除其唯一的 CDC-009 告警，另一条仍有 CDC-004 和 CDC-008。CDC 路径总数为 1,535 → 1,521，已同步路径 677 条，时序例外覆盖的未同步路径 213 条。严格验收仍阻断，CLI 两次均退出 3。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**886/886 项 CTest** 通过。
- 主回归用例的九个寄存器中，四个固定电平、五个归到 `P`，其中两个使用下降沿。严格验收保留四条固定时钟告警。被固定电平封锁的同步输入退出依赖检查。独立反例仍报告可达的 X，以及活动时钟路径中的组合环路。
- 对比 109 个 SystemVerilog 和 VHDL 工程配置。ao486 是唯一存在分析变化的配置，更新后的语料检查已通过。109 个配置的严格验收结论一致，`CDC-UNDRIVEN` 诊断总数均为 2,858。
- arm64 DMG 和 tar.gz 已生成。DMG 完整性、Cocoa 应用的本地临时签名和两个归档的 SHA-256 均通过校验。打包的 CLI 和原生 GUI 验证了固定分支及可达 X 的反例。Cam2DVI 默认 60 Hz 整板报告与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/nested-clock-packages"
```
