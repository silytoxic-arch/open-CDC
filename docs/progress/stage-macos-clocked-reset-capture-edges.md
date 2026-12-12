# 有发射时钟的异步复位捕获边沿

基线为本地提交 `0c4d596`，OpenCDC 0.96.1、Strict CDC 策略 65。由 A 域寄存器驱动的异步复位同时到达 B、C 两个捕获域时，基线只报告 A 到 B。捕获时钟由逻辑选择极性时，基线只报告其中一个边沿。

策略 66 按发射时钟、捕获边沿和时钟关系分别检查复位释放。同一发射时钟下，具有相同关系且到达同一捕获边沿的发射边沿归入同一组。限定时序例外按该组可达的发射和捕获边沿匹配。每条物理复位连接计一次，原有报告组继续沿用原指纹，新增组有各自的指纹。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，921 项 CTest 全部通过。九个定向案例覆盖多捕获域、双极性、限定时钟和边沿的例外、未知关系、同步假设、多个发射时钟、单捕获域和相关时钟。补充复现还确认，同一捕获组在加入额外接收寄存器后沿用原指纹。
- 对照了 SystemVerilog 与 VHDL 语料中的 109 个固定配置，所有 Strict CDC 验收判定一致。Template、NES、SNES、C64 和 Atari800 五个 MiSTer 工程各恢复两条路径。新增路径源于 `sys_top.mcp23009.flg_present` 和 `sys_top.mcp23009.flg_mode`，从 `FPGA_CLK2_50` 到 `vgaclk_ddr` 的另一候选捕获域，每组有两个接收成员。五个工程的 `sys_top.sdc:76` 已有覆盖这两条路径的 `set_false_path`。更新后的五项语料断言均通过，物理复位连接计数一致。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。两个包内的 CLI 为九个案例生成相同报告。DMG 镜像、应用的 ad hoc 签名和打包后的 GUI 均通过验证。Cam2DVI 默认 60 Hz 整板配置仍报告 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/clocked-reset-packages"
```
