# 按项目配置检查同步级数

基线为本地提交 `8637c90`，OpenCDC 0.96.1、Strict CDC 策略 69。基线在最低要求为一级时仍拒绝直接的单比特一级同步。要求三级时，两级 Gray 链在识别出有效编码后可错误通过验收。

策略 70 在项目明确允许一级时识别逐拍采样的单比特一级同步。CDC-007 脉冲捕获和切换事件间隔仍独立检查。已识别的多比特同步链按最短级数检查项目要求。协议识别完成后记录级数是否满足要求，所以原有 Gray 步进和其他协议事实仍可审查。豁免级数命中后，协议待确认的路径继续标为待复核。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过。921 项 CTest 全部通过，包含更新后的 README 控制台示例。
- 定向用例覆盖一级和两级的单比特路径、一级脉冲风险、两级和三级 Gray 链、七级和八级的上限边界，以及有无独立协议待确认的级数豁免。
- 对照 109 个 SystemVerilog 与 VHDL 固定配置。扣除策略版本后，CDC 路径、诊断、时钟分析、Strict CDC 判定和建议 SDC 一致。
- 使用独立的真实工程副本将最低级数设为三。Cam2DVI 的 243 个既有跨域中，64 条 DDR 接收相关的两级多比特路径新增 CDC-002，时钟关系仍待确认。Chiplab 新增 3 条多比特 CDC-002。SURF FIFO 和 PGP3 核心没有新增级数命中。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。打包的 CLI 通过九个定向用例，DMG 中采用 ad hoc 签名的 Cocoa 应用验证了一级同步、级数不足和两种豁免结果。Cam2DVI 默认 60 Hz 整板配置仍报告 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/sync-depth-final-packages"
```
