# 报告 CDC 依赖中的无驱动信号

基线为本地提交 `926a74e`，OpenCDC 0.96.1。Verilog 和 VHDL 的最小复现均由寄存器采样一个已声明但无驱动的信号。旧版把它作为没有上游来源的空锥处理，Strict CDC 返回 `0`。新版产生 `CDC-UNDRIVEN` 和 `undriven-dependencies` 阻断，返回 `5`。

新版按实例和网聚合，每条告警给出观测到的最低位及信号声明或开放端口绑定位置。覆盖寄存器输入和输出延时检查实际追踪的依赖。常量驱动、未被追踪的信号，以及写入永久禁用的寄存器数据输入均保留原有验收行为。告警描述展开后的模型，便于同时排查 HDL 接线和建模缺口。桌面报告中的 **View messages** 使用专用筛选，并支持 **Open source** 跳转。HTML 链接至诊断，JSON 沿用格式版本 2。Strict CDC 策略版本升至 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **817/817**，涵盖部分向量、组合逻辑、受约束输出、按网去重、常量与禁用写入对照，以及桌面诊断导航。带有一条已同步跨域的对照工程验证了未定时输出扫描的边界。
- DE2-115 新增两条诊断，均可在原 RTL 追溯。顶层把 `phy1_txd` 和 `phy1_tx_ctl` 接到板载第二个以太网接口，`fpga_core.v` 只声明这两个输出。相关 CDC 路径和时钟归域保持一致。
- 对照 **109 个固定 SV/VHDL 工程配置**。其中 64 个配置新增共 2,983 条无驱动网诊断。归域、路径、组合环路截断、其他诊断和原有验收结论一致。
- 只读 DMG 中的原生 Qt 和 CLI 验证覆盖 Verilog、VHDL、DE2-115 与 Template MiSTer。Cam2DVI 报告 `i2c_config.v:28` 声明的 `i2c_read_req` 无驱动，仍有 20 个时钟、7,006 个归域寄存器和 226 条路径。DMG 与压缩包的定向 CLI 报告、内置 README 和验收说明一致。DMG 完整性、本地临时签名与 SHA-256 校验通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/undriven-dependencies-packages"
```
