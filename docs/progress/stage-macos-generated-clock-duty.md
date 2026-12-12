# 数值生成时钟的占空比与反相

基线为本地提交 `3b2c59c`，版本 OpenCDC 0.96.1。旧版读取 `create_generated_clock -duty_cycle`，但未使用该值。最小用例声明 0% 占空比，旧版 Strict CDC 通过并返回 0。策略 14 对非有限值、重复参数以及小于等于 0% 或大于等于 100% 的值报告 `CON-PARSE`。同一用例现返回 1，且保留电路自身的推断时钟。

明确的占空比以主时钟的首个上升沿为起点，以派生周期乘以占空比计算高电平长度。反相会交换已知波形的边沿极性。1:1 时钟继承主时钟波形，简单二分频默认产生 50% 波形。其他数值比例在占空比省略时保留周期结果。明确请求波形却缺少必要参考波形时，报告诊断并阻断 Strict CDC。SDC 的 `get_property PERIOD` 与时钟分析共用计算，下一级 `-edges` 可引用计算后的波形。这里建模时钟声明，板级边沿与时序仍由 STA 验证。[Gowin Design Constraints](https://www.gowinsemi.com/upload/database_doc/2/document/5bfcfd099cf5f.pdf?_file=database_doc%2F2%2Fdocument%2F5bfcfd099cf5f.pdf) · [Quartus create_generated_clock](https://resources.altera.com/quartushelp/25.1/tafs/tafs/tcl_pkg_sdc_ver_1.5_cmd_create_generated_clock.htm)

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 版 **853/853 项 CTest** 通过。CLI 和 Qt 验收覆盖明确占空比、反相、非法占空比和无法求得反相波形的比例。下游边沿与 Tcl 周期查询使用相同的已计算波形。单独在 CLI 上核实了 Quartus 分数写法、1:1 反相和默认二分频。
- Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，根许可证 Apache-2.0，器件 GW5AST-LV138FPG676AES，顶层 `top`。重新使用原始帧缓冲和 DDR3 PHY 网表，在导出的 OpenCDC 工程中显式选取上游默认禁用的 `TMDS_30HZ.sdc`。现在 `cmos_vsync` 的周期为 1,000 ns，边沿为 0 和 500 ns，`cmos_pclk` 的周期为 10 ns，边沿为 0 和 5 ns。原约束的两条声明都是 50% 占空比。7,006 个寄存器的归域结果、422 条 CDC 路径及严格验收的既有阻断项均与基线一致。[原始 30 Hz 约束](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi/src/TMDS_30HZ.sdc)
- 两组语料共对比 **109 个工程配置**。CDC 结果及验收结论全部一致，`CDC-UNDRIVEN` 均为 2,860 项。RGMII 的 1:1 测试约束报告 `gtx_clk90` 的边沿 0 和 4 ns，SURF Gigabit Ethernet 配置的二分频 `sys62` 报告 0 和 8 ns。另有五个配置的诊断顺序发生变化，诊断集合一致。
- 本机生成 ARM64 DMG 和 tar.gz。DMG 应用通过本地签名验证，包内 CLI 和原生 Cocoa Qt 验收与预期一致，两个包均通过 SHA-256 校验。包内 CLI 重跑 30 Hz 配置及原板默认的 60 Hz 配置。60 Hz 配置的 `cmos_pclk_div2` 补齐了 11.76 ns 周期内的 0 和 5.88 ns 边沿，其余时钟模型、CDC 结果和验收阻断项一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/generated-duty-packages"
```
