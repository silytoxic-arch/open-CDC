# 数据限定信号和握手应答的同步级数

基线为本地提交 `94bde49`，OpenCDC 0.96.1、Strict CDC 策略 70。最低要求三级时，两级的请求信号仍可把另一条总线从 CDC-003 改为限定数据。如果请求使用打包移位寄存器，基线也会把同一寄存器的末级证据错误用于第二级或无关位。

策略 71 按实际寄存器位登记达到配置级数的同步输出。控制搜索从当前跨域涉及的目的位出发，追踪经过注册逻辑的控制信号时也沿对应的数据位继续。遇到不连续的位号区间时，使用实际引脚依赖验证被读取的位。复杂依赖超过追踪上限时，缺少位级证据的候选不会成为限定信号。握手应答链和 Gray FIFO 指针链也按配置核对级数。CDC-002 的豁免保留独立数据路径上的 CDC-003。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，921 项 CTest 全部通过。
- 16 个定向用例覆盖分开的两级和三级控制信号、打包的早期位与末级位、不相关的目的位选择和混合控制位、不连续的末级位、仅豁免控制级数，以及单独和打包的握手应答。握手只在请求取值和应答链都达到要求时得到识别。
- 在三级设置的真实工程副本中，SURF FIFO 和 PGP3 核心的限定和 FIFO 类型保持一致。Cam2DVI 的写 FIFO 原先用第二级 `rq2_wptr_7_s1` 证明 RAM 读取受到限定。改动为使用该指针的 128 条既有路径恢复独立的 CDC-003，跨域路径仍为 243 条。
- 109 个固定配置逐项对照，严格验收判定和跨域总数一致。12 个配置的路径描述或同步器归组有变化。其中 MiSTer 的视频插值路径和 BrianHG 的行缓冲地址路径失去未经位级证明的限定，重新接受相关 CDC 规则检查。已核验并更新 12 条相关语料断言，包含基线已存在的诊断计数。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。打包 CLI 通过 16 个定向用例，DMG 内采用 ad hoc 签名的 Cocoa 应用通过四个验收场景。Cam2DVI 默认 60 Hz 的 243 条路径报告与策略 70 一致。
```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/control-bit-depth-packages"
```
