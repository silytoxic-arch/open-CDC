# 固定阻塞电平的数据门

基线为本地提交 `283a9c1`、OpenCDC 0.96.1、Strict CDC 策略 38。基线遇到 AND 的一个输入固定为零或 OR 的一个输入固定为一时，仍追踪另一侧输入。缩减用例因此报告 3 条跨域路径和 2 条无驱动诊断。

策略 39 通过共享的固定电平求值识别逐位 AND/OR 和单比特逻辑 AND/OR 的阻塞电平。数据锥、路径重建和汇聚分析均使用可达输入。固定缩减用例只保留 `launch → q_live` 和 `absent_live` 的无驱动诊断。恢复动态控制后，8 条跨域路径与两条无驱动诊断均保留。宽总线的共享数据锥在一侧对所有位均有阻塞电平时清空，其他宽总线维持整段追踪。回归覆盖 8,192 位整段遮蔽、8,192 位动态通路及窄总线局部遮蔽。

关闭的两拍数据链若首拍的固定门输入等于其单一有效异步复位值，且末级未用于驱动异步复位，则把相关寄存器归回原始异步复位组。若末级驱动其他寄存器的异步复位，则保留同步释放值的校验和 CDC-006 阻断。

## 真实工程影响

- NES MiSTer 的 `rtl/nes.v` 在 APU 实例将 `MMC5` 接零，`rtl/apu.sv` 的 `MMC5 && allow_us` 固定为零。策略 39 移除了 `Squ2.allow_us` 的无驱动诊断，保留 673 条跨域路径。
- NES、SNES、C64、Atari800、Genesis 和 Template 的 `ascal` 用 `RAMSIZE - 1` 屏蔽 `i_wadrs` 的高位。报告中的写地址跨域宽度由 32 位缩至 23 位，SNES 配置缩至 21 位。
- ao486 的 `VGA_SCALER=1` 使 `vgas_en` 固定有效，屏蔽复合同步与彩色副载波到 `subcarrier_out` 的两条路径。MPU 模式下固定为零的 `IER(1)` 屏蔽 `TF_empty` 的两条 FIFO 依赖。报告由 1,530 条变为 1,526 条，已同步与未同步分别为 674 条和 852 条。更新后的语料断言匹配 CLI 实测结果。
- Tang Mega 138K Pro 音频工程的顶层将 SD 卡的 `wr_start_en` 接零。禁止写入后，`wr_en_d0` 与 `wr_en_d1` 仍在原始异步复位组内。最终整板 CDC 报告与基线一致。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。900/900 项 CTest 通过，含 CLI 与 Cocoa GUI 验收。
- 使用语料脚本固定的上游版本对比 109 个工程配置。严格判定全部一致，`CDC-UNDRIVEN` 从 2,858 条降至 2,857 条。
- 102,378 寄存器基准的 17,788 条跨域路径和规则计数一致。两版各执行三次，耗时中位数为 0.867 秒与 0.849 秒，峰值 RSS 为 409.9 MB 与 402.1 MB。这是同机样本。
- 1,023,456 寄存器基准的 177,745 条跨域路径和规则计数一致。两版各执行一次，耗时分别为 20.83 秒与 20.69 秒，峰值 RSS 为 2,893.3 MB 与 2,883.5 MB。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。包内 CLI 和原生 GUI 通过验证，DMG 应用使用本地临时签名。Cam2DVI 默认 60 Hz 整板报告与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/fixed-gate-packages"
```
