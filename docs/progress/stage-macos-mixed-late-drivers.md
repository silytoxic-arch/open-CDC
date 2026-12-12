# 混合语言绑定后的多驱动检查

基线为本地提交 `ed9e9f1`，OpenCDC 0.96.1。SystemVerilog 网 `q` 同时接到 VHDL 实例输出和本地连续赋值时，早期驱动检查看不到显式连接的 VHDL 输出方向。最小复现的旧版 Strict CDC 返回 `0`。新版在混合绑定明确输出方向和位范围后执行同一套多驱动规则，报告 `IR-MULTIDRIVER`，验收返回 `1`。

检查按实际相交的位报告，包含网名和两个驱动来源。不重叠的切片保持有效。显式解析的内部网保留多个驱动贡献。恒定高阻回退可让出绑定输出已驱动的位，其余位保留高阻。Strict CDC 策略保持版本 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **824/824**，包含本地驱动与 VHDL 输出竞争、两个 VHDL 输出部分重叠、无重叠、高阻切片回退、显式解析网及原生 Qt 验收。
- ao486 MiSTer 固定提交 `628ddbcb101f836812981b06367b5080161fad4f`，实验关注 BSD 许可的 VGA RTL，Cyclone V `5CSEBA6U23I7`，顶层 `sys_top`，保留 `sys/sys_top.sdc` 和 `ao486.sdc`。原工程在新版保持 1,523 条路径与零分析错误。在工作副本中注入对 `plane_ram_q[0][3]` 的本地赋值，旧版仍给出 1,523 条路径与零分析错误。新版定位位 3、本地赋值和 `plane_ram_0.q_b` 的冲突。
- 对照 **109 个固定 SV/VHDL 工程配置**，CDC 路径、时钟归域、诊断内容和严格验收结果一致。3 个配置的既有诊断顺序有差异。
- 只读 DMG 的原生 Qt 与 CLI 验证六个定向用例和 Template MiSTer。包内 CLI 复验 ao486 的原工程与注入用例，Cam2DVI 保持原有报告。安装包和压缩包的定向 JSON 一致，DMG 完整性、应用本地临时签名和 SHA-256 校验通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/mixed-late-drivers-packages"
```
