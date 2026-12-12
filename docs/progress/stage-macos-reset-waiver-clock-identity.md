# 异步复位豁免按实际捕获边沿匹配

基线为本地提交 `5882491`，OpenCDC 0.96.1、Strict CDC 策略 66。复现工程有两个时钟，`B` 驱动 `q0` 的下降沿，名为 `B (negedge)` 的另一时钟驱动 `q1` 的上升沿。报告中两条外部复位路径原先均使用指纹 `e96d2b2cf7d8425f`。一条为 `q0` 添加的 CDC-006 豁免匹配两次，导致 Strict CDC 通过。

策略 67 检测实际时钟名与另一时钟下降沿显示名的重合。受影响的异步复位路径按实际时钟名和捕获边沿生成独立指纹，路径详情列出具体时钟名与边沿。只要两个时钟仍存在，增删接收寄存器不会在这两条路径之间转移豁免。使用旧指纹的豁免报告为 `WAIVER-UNUSED`，复核后可按当前指纹重新登记。常规复位路径沿用已有指纹。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建完成，921 项 CTest 全部通过。
- CLI 回归覆盖外部复位和寄存器发射的复位。旧指纹匹配零次，按新指纹豁免一条时，另一捕获路径继续阻断验收。分别复核两条路径并各添加一条豁免后，Strict CDC 通过。另验证了移除一个外部复位接收端时，剩余路径的指纹保持一致。
- 对照 109 个 SystemVerilog 与 VHDL 工程配置。扣除策略版本后，比对的 CDC 路径、诊断、时钟分析、Strict CDC 判定和建议 SDC 一致。Cam2DVI 默认 60 Hz 整板配置仍报告 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。
- macOS arm64 DMG 和 tar.gz 通过 SHA-256 校验，DMG 内的应用采用 ad hoc 签名。两个包的 CLI 以及 DMG 内的 Cocoa 应用都通过了按捕获时钟和边沿匹配的豁免验证。打包后的 HTML 路径详情列出了实际捕获时钟和边沿。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/reset-waiver-packages"
```
