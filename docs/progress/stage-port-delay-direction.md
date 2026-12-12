# 校验输入和输出延迟的端口方向

基线为本地提交 `a53499d`，OpenCDC 0.96.1。最小工程中，输出 `q` 直接转发输入 `d`。上一构建对 `q` 应用输入延迟时会沿别名给 `d` 归域，并使 Strict CDC 通过。对 `d` 应用输出延迟时会把它误报成输出跨域。

解析器现在先校验声明方向，再处理物理连线。输入延迟接受输入和双向端口，输出延迟接受输出和双向端口。集合同时匹配有效和方向错误的对象时，错误对象进入现有的分析错误阻断项，有效端口仍参与分析。 [Vivado 输入延迟](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Add-Delay-Input-Delay-Command-Option) · [Vivado 输出延迟](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Add-Delay-Output-Delay-Command-Option) · [Quartus 输入延迟](https://docs.altera.com/r/docs/683432/25.3/quartus-prime-pro-edition-user-guide-scripting/set_input_delay-quartus-sdc) · [Quartus 输出延迟](https://docs.altera.com/r/docs/683432/25.3/quartus-prime-pro-edition-user-guide-scripting/set_output_delay-quartus-sdc)

层级 XDC 的 `get_ports` 先在当前约束作用域的实例接口匹配通配符，再逐位追踪到直连的顶层端口，因此层级声明与顶层声明使用同一端口位和同一套覆盖规则。经过组合逻辑或没有外部连接的层级位会报错。可直接映射的同组位仍参与分析。只有外部接收路径的双向端口保留输入 CDC 检查，输出检查要求有设计内部的驱动。 [Vivado 层级 XDC](https://docs.amd.com/r/2022.2-English/ug903-vivado-using-constraints/XDC-Scoping-Mechanism)

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3，项目告警作为错误。Release CTest **781/781**，包含方向错误、混合集合、直接层级与经过逻辑的位、双向输入和三态输出。
- 上一安装包的误用输入延迟用例返回 0，误用输出延迟和跨层级覆盖用例均返回 5。修复后两个方向错误用例均返回 1，合法的顶层和层级用例均返回 0。混合集合保留合法输出的跨域记录，同时返回 1。通过 VHDL 重跑顶层正反例及混合集合，得到相同的退出码和 CDC 结果。
- 对照上一安装包分析 **107 个固定真实工程配置**，104 个完全一致。三个 BrianHG DDR3 配置的 `HDMI*` 同时匹配了输入 `HDMI_TX_INT` 和有效输出。每个配置将两份误报替换为对应的方向错误，保留其余四份输出跨域记录。展开、时钟和寄存器间 CDC 路径均一致。上游提交为 `a2b1746fe97a9f1b77a3682afc05701437f8a9c7`。
- 只读挂载 DMG 后运行 arm64 CLI 与原生 Qt，五组用例的 Strict CDC 结果一致。压缩包 CLI 的 JSON 与 DMG 一致，比较时忽略启动时间和运行耗时。压缩包复测的仅接收双向端口保留一条输入跨域，输出跨域为零。
- Cam2DVI 原始工程和公开 Gowin 网表通过直接分析及导出后重开对照。与上一构建相比，诊断、展开、时钟、CDC 和严格验收一致，包含 20 个时钟、7,006 个归域寄存器和 226 条路径。已核验 DMG 完整性、应用的本地临时签名和两份安装包的 SHA-256。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/port-delay-direction-packages"
```
