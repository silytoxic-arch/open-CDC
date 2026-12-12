# 按固定比较结果追踪实际分支

基线为本地提交 `dcc09a9`，OpenCDC 0.96.1、Strict CDC 策略 78。在相等或不等比较的两个操作数中，只要同一位置的已知二进制值不同，就能决定比较结果。基线仍会依赖该比较中剩余的同步总线，把始终放行的跨域标为限定数据，也会报告经由恒假使能的数据。

策略 79 在共享常量求值中处理这一情况。决定性位可以来自字面量，也可以通过连线或已证明固定的逻辑得到。其余位置包含 X/Z 时，已知位不同仍可决定等于和不等于的结果。无法按已知位确定结果的比较继续保留依赖。时钟分析将结果固定的时钟识别为停钟，顺序依赖图按实际使能和选择结果追踪活动数据分支。

## macOS 验证

- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建和 921 项本机 CTest 全部通过。
- 七个数据用例覆盖恒真使能、恒假使能、经别名连接的常量、包含 X 的确定不匹配、数据多路选择、可成立的动态比较和结果未确定的比较。恒真的用例保留 CDC-003，恒假的用例排除失活数据，动态比较按结构继续分析。
- 停钟用例覆盖由比较得到的固定 0 和固定 1，正常的第三个时钟仍解析为活动时钟。
- 打包 CLI 和采用 ad hoc 签名的 Cocoa 应用验证七个数据用例，打包 CLI 另验证停钟用例。两种安装文件通过 SHA-256 校验。
- Cam2DVI 60 Hz 整板保持 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。Cam2DVI、Chiplab、SURF FIFO 与 SURF PGP3 按三级同步要求对照的路径分类一致。

## 真实工程对照

对 109 个固定的 SystemVerilog 与 VHDL 工程配置分别用策略 78 和 79 执行 `analyze --require-clean --json --suggest-sdc`。严格验收的最终判定、时钟分析和建议 SDC 均一致。两个配置出现报告变化。

- Basys3 XADC 的 `counter3bit` 将一位未驱动的 `rst` 与 `3'b111` 相比。零扩展后的高位保证不等，分析移除了该失活复位分支的未驱动诊断。其余诊断保留。
- MiSTer ao486 的 UART 状态到 MPU 读数据有一条跨域被排除，路径总数由 1,539 降为 1,538，已同步数为 273。该配置的依赖和同步结构详情随之更新。

两项受影响的语料检查均与本机输出匹配。Basys3 条目补录了当前保留的两条警告。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/qualifier-constant-packages"
```
