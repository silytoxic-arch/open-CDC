# 按实际读取位匹配派生握手应答

基线为本地提交 `d0561c4`，OpenCDC 0.96.1、Strict CDC 策略 71。请求在打包移位寄存器的第 2 位达到三级要求。一个返回跨域的本地标志只读取第 1、3 位，基线仍将第 2 位所在的连续区间视为读出证据，把对应的限定数据标为握手。

策略 72 对仅与读取区间内部相交的候选沿实际引脚位查找。无论读出标志直接返回，还是再经一级本地寄存器，实际依赖合格请求位时可以识别握手。复现中的反向路径仍单独报告，数据路径保留限定数据判定和稳定性待复核条件。复杂依赖超过追踪上限时保留现有的限定数据分类，缺少证据的应答不会升级为握手。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，921 项 CTest 全部通过。
- 四个新增定向用例覆盖只读取第 1、3 位与实际读取第 2 位，以及各自再经一级本地寄存器的情况。只读取第 1、3 位时维持限定数据，加入第 2 位时识别为握手。所有用例保持独立的反向跨域报告。
- 对照了 109 个 SystemVerilog 与 VHDL 固定配置。扣除策略版本后，CDC 路径、诊断、时钟分析、严格验收判定和建议 SDC 一致。
- 对 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3 分别按三级同步要求复查，同步器类型与策略 71 一致。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。打包 CLI 验证 20 个控制路径用例，DMG 内采用 ad hoc 签名的 Cocoa 应用验证六个场景，所有协议待复核项继续阻断严格验收。默认 60 Hz 的 Cam2DVI 整板仍报告 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。
```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/ack-evidence-packages"
```
