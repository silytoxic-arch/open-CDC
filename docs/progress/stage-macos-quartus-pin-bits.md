# Quartus 引脚集合的位成员

基线为本地提交 `d8b02c9`，软件版本为 OpenCDC 0.96.1。根据 Quartus 的总线查询示例，`get_pins {u|data[*]}` 应为每个命中的总线位返回一个引脚。旧版把实例端口和寄存器引脚各合成一个带通配符名称的对象，导致缩减工程跳过按位计数保护的输入延迟声明。[Quartus 总线引脚示例](https://docs.altera.com/r/docs/683236/25.3/quartus-prime-pro-edition-user-guide/sdc-on-rtl-example-targeting-pins-using-wildcards) · [Quartus 寄存器引脚示例](https://docs.altera.com/r/docs/683236/25.3/quartus-prime-pro-edition-user-guide/sdc-on-rtl-example-targeting-pins-in-cells)

Strict CDC 策略 22 展开显式索引通配模式，返回可逐个回查的引脚名。数据、时钟和复位等引脚指向的实际网络保持不变，反查所属寄存器时保留索引，以免路径例外扩到同一总线的其他位。已知寄存器的越界位保持未匹配，即使外层实例有同名端口。缩减工程未归域而跳过的输入源从 1 个降为 0 个，Strict CDC 退出码从 5 变为 0。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**868/868 项 CTest** 通过。用例覆盖升序声明的总线、`[*]` 和 `[?]`、带实体名的层次路径、成员名称回查、越界索引和单个数据引脚的路径例外。
- 完整 MiSTVGA 使用提交 `6de2899da398524183b22484d996498793a50589`，Arria V GX `5AGXFB3H4F35C4`，顶层 `a5gx_mistvga_top`。原约束中的 `reg_init[0]` 时钟引脚仍在内置模型的接口之外。841 个寄存器的归域、316 条 CDC 路径、诊断集合及严格验收退出码 3 均与基线一致。
- 比较了 **109 个工程配置**。时钟模型、CDC 路径和严格验收结论与基线一致。4 个配置仅改变诊断顺序，两版均报告 2,860 项 `CDC-UNDRIVEN`。
- arm64 DMG 应用通过本地临时签名校验，DMG 与 tar.gz 的 CLI 与本机构建逐字节一致，两种包均通过 SHA-256 校验。包内 CLI 和 Cocoa 应用对四个引脚与正则的正反用例给出一致结果。Cam2DVI 默认 60 Hz 配置与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/quartus-pin-bits-packages"
```
