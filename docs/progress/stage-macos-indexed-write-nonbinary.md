# macOS 非二值写入下标

以 `eabf3c7` 为基线，将 Strict CDC 更新至策略 216。确定含 X 或 Z 的 Verilog 写入下标会使写入失效。此前这类下标被当作未知地址，分析可能报告一条硬件模型中未发生的写入跨域。四态表达式转为二态时，X/Z 先变为 0，因此转换后仍可产生合法写入。 [IEEE 1800-2017 §11.5.1 写入规则](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=281) · [§6.11.2 二态转换](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=105)

Verilog 前端在下标含字面 X/Z 时保留旧值。跨层物理驱动能够证明任意下标位恒为 X/Z 时，常量分析、时钟追踪和 CDC 数据分析均按零宽写入处理。仍可能获得有效二值地址的写入保持保守追踪。显式二态转换以及跨端口的二态转换保留 X/Z 变为 0 的语义。未应用 Verilog 写入语义的 IR 单元保持原逻辑。

## 定向对照

| 用例 | 策略 215 | 策略 216 |
|---|---|---|
| X 下标通过输入端口传入，旧值为零 | 误报一条写入跨域 | 旧值继续驱动，验收通过 |
| 65 位地址的最高位恒为 Z 或嵌套选择使用 X | 报告虚假写入路径 | 同域用例通过 |
| 含 X 的写入被取消，保留来自 A 的旧值 | 报告一条跨域 | 按直连旧值报告同一条真实跨域 |
| X/Z 经二态端口、输出连接或显式标量转换后可得到有效地址 | 将四态值保守处理，报告路径 | 核验转换后的写入并保留真实跨域 |
| 显式转换至二态数组，或读取 packed 结构体的二态成员 | 转换未完整建模 | 转换后报告一条真实写入跨域 |
| 同一位在运行时可能为 X 或 0 | 写入路径参与验收 | 保留实际可写的二值分支 |

既有动态写入时钟用例在已证实的 X 下标下保留旧值的时钟和捕获沿。X/Z 出现在仍可写入的数据端或原值端时，时钟覆盖缺口继续阻断验收。

数组转换按扁平 IR 的声明顺序处理二态元素，packed 结构体在读取二态成员时进行转换。 [IEEE 1800-2017 §6.24.3 位流转换](https://fpga.mit.edu/6205/_static/F23/documentation/1800-2017.pdf#page=136) · [§7.2.1 packed 结构体](https://fpga.mit.edu/6205/_static/F23/documentation/1800-2017.pdf#page=141)

## macOS 构建和回归

在 macOS 15.3.1 arm64 上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 完成离线 Release 构建。全部 1,003 项 CTest 通过。

OpenCDC 0.96.1 DMG 通过镜像、应用签名和 SHA-256 校验。包内 CLI 和 Cocoa 应用都验证了确定无效的写入保留旧值。旧值中的真实 A 到 B 异步跨域仍阻断验收。两个程序的最低部署目标均为 macOS 15.0。

## 固定工程对照

使用策略 215 和 216 本地复跑 109 个固定工程配置。验收结论、时钟报告和建议 SDC 一致。两轮均报告 1,352 条未驱动依赖诊断。12 个配置的 RTL 报告因二态转换而调整单元和网络统计。4 个配置共 9 条 CDC 路径的内部临时节点编号发生变化。单独复跑这 4 个配置并去除临时编号后，CDC 报告逐项一致，没有增减任何路径或变更指纹。

C64 的 `msum` 由 `ntsc` 在两个频率常量之间选择。转换现在覆盖整个选择表达式，RTL 报告将它表示为组合数据和二态转换，先前的同步复位启发式标注消失。该工程的跨域验收一致。

SystemVerilog 工程脚本通过 65 项检查，VHDL 工程脚本通过 49 项检查。两套脚本的既有断言全部通过。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
