# 位级别名环路去重

基线为本地提交 `2a1989f`，版本为 OpenCDC 0.96.1。缩减工程包含 `a ↔ b` 和 `c ↔ d` 两个环路。寄存器和定时输出从不同别名读取 `a ↔ b`，基线把两个环路报告为四处切断。

Strict CDC 策略 25 对纯连线或端口绑定构成的环路逐位去重。首个命中记录所有环路成员，后续读取复用同一记录。报告选择源码位置靠前的环路成员及其驱动连接。复现工程的切断数由四降为二，仍以退出码 5 阻断验收。普通组合单元的依赖切断和同一总线中独立的不同位继续分别记录。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**873/873 项 CTest** 通过。回归包含跨阶段重复读取、独立位环路、两侧连接位置、定时输出环路和无环路对照。
- 附加缩减工程中，自反馈连线与跨实例端口的反馈各报告一次。后者指向实际存在的 `connection.i → connection.o` 赋值。固定 MiSTVGA 工程的 841 个寄存器归域、316 条 CDC 路径和严格验收结果与基线一致。
- 比较了 **109 个工程配置**，诊断、时钟模型、CDC 数据和严格验收结论均与基线逐项一致，两版均报告 2,860 条 `CDC-UNDRIVEN`。
- DMG 和 tar.gz 均通过 SHA-256 校验，包内 CLI 与本机构建逐字节一致。DMG 应用通过本地临时签名核验，包内 CLI 和原生 Cocoa 应用在四个正反用例给出一致的验收结论。Cam2DVI 默认 60 Hz 配置的分析结果与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/alias-cycles-packages"
```
