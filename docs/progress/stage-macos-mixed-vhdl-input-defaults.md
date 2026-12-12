# 混合语言实例保留 VHDL 输入默认值

基线为本地提交 `4b9c0cc`，OpenCDC 0.96.1。SystemVerilog 实例省略 VHDL 输入或显式留空时，旧版把它绑定为空信号。最小复现触发两条 `CDC-UNDRIVEN`，Strict CDC 返回 `5`。新版在对应实体的泛型取值下求出已声明的静态默认值。对于 `W=4` 和 `INIT=9`，省略、命名留空和位置式留空均绑定为 `4'b1001`，验收返回 `0`。位置式留空占用原来的序号，后续输出保持连接。显式接线和四态字面量保留，缺少默认值的输入仍触发无驱动诊断。跨语言 `.*` 仍需显式端口连接，分析器会报告通配符绑定为未支持。Strict CDC 保持策略版本 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **820/820**，覆盖同一实体的不同泛型、明确接线、位置保留、记录字段布局、无默认值对照、通配符诊断和 Qt 验收。
- Template MiSTer 固定提交 `e901a9fa6548f4eb024619357b89d48be94fd9f8`，框架许可 GPL-2.0，Cyclone V `5CSEBA6U23I7`，顶层 `sys_top`。保留原 Quartus 工程和约束，`ascal.vhd` 的 `o_border` 和 `format` 恢复默认值，告警数从 80 降到 78，CDC 路径保持 485 条。
- ao486 MiSTer 固定提交 `628ddbcb101f836812981b06367b5080161fad4f`，VGA 和 RAM 包装层位于 BSD 许可的 `rtl`，同一器件和顶层。保留 `sys/sys_top.sdc` 与 `ao486.sdc`，路径从 1,556 降到 1,523。旧版对照仅在六个 VGA RAM 实例显式接入 `wren_b=0`，得到与新版逐项相同的 1,523 个路径身份及分类。消失的 33 条路径均关联这些 RAM 的 B 写入或它对 A 侧读取的依赖。仍有 213 条未同步路径关联时序例外。
- 最终二进制对照 **109 个固定 SV/VHDL 工程配置**。7 个 MiSTer 配置共减少 123 条无驱动诊断，ao486 是唯一发生路径变化的配置。全部真实工程的验收结论一致。另有 4 个配置的既有诊断只调整显示顺序。
- 只读 DMG 的原生 Qt 与 CLI 验证覆盖有默认值、无默认值、通配符和 Template MiSTer。包内 CLI 复核了 ao486，Cam2DVI 保持原有分析和诊断。两个产物的定向 JSON 报告一致，DMG 完整性、应用本地临时签名和 SHA-256 校验通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/mixed-vhdl-input-defaults-packages"
```
