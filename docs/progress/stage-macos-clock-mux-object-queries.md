# 复用时钟对象查询的物理域

基线为本地提交 `60908fc`，OpenCDC 0.96.1、Strict CDC 策略 61。按物理复用输出执行 `get_clocks -of_objects` 时，旧版同时返回输出域和输入候选域。将主时钟 A 与复用输出分别放入两个互斥组会报告成员重叠。按复用输出别名指定的 false path 也会把无关的 A 到 B 路径标记为异步。单时钟 I/O 延时因选择三项而报错。

策略 62 让寄存器捕获域和时钟对象查询使用相同的物理选择。复用输出引脚、连线以及无负载的直接别名都指向同一域。对该域可应用时钟分组、定向路径例外、时钟筛选和 I/O 延时。显式生成时钟可用该域作为主时钟，扩展查询可选出其后代。参考边沿分析仍能匹配明确指定的输入分支。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，921 项 CTest 全部通过。六个定向案例覆盖分组、false path、周期筛选、输出延时、生成时钟主时钟选择和后代扩展。分组及路径例外只作用于选中的物理域，A 到 B 的跨域关系保持未知。没有已验证周期的复用输出不会匹配正周期筛选。输出延时案例将 B 到复用域的输出跨域纳入报告。生成时钟保留正确的物理主时钟关系。
- 对比 SystemVerilog 与 VHDL 语料的 109 个固定配置，诊断、时钟模型、跨域报告、严格验收判定和建议 SDC 均一致。报告中的严格验收策略编号更新为 62。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。包内 CLI 为六个案例生成相同报告，DMG 的 ad hoc 签名和 Cocoa 应用通过验证。Gowin Cam2DVI 默认 60 Hz 整板保留 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/mux-object-packages"
```
