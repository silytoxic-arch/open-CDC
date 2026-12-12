# macOS 四态下标的有效地址与无效分支

以 `42e4727` 为基线，将 Strict CDC 更新至策略 223。内层查表的输出可能同时包含可验证的二值结果和 X/Z。在实测用例中，65 位下标受高低位同源约束，内层读取只可能得到 0 或 X。策略 222 无法完整追踪以该结果作为下标的外层读写，可能排除实际的捕获寄存器。 [IEEE 1800-2017 §11.5.1 位选和切片](https://rfsoc.mit.edu/6S965/_static/F24/documentation/1800-2017.pdf#page=280) · [§11.5.1 切片边界](https://rfsoc.mit.edu/6S965/_static/F24/documentation/1800-2017.pdf#page=281)

对具备可验证物理驱动且定义了无效地址行为的读写，分析独立考虑二值编码与 X/Z 分支。当下标的二值分支可以证明只有一个电平时，候选分析使用该电平，CDC 依赖仍保留切换下标的实际驱动。无效读取使用相应类型的结果，动态写入的无效分支保留旧值。直接观测到的无效读取加入现有严格验收条目。工程清单及报告结构沿用现有格式。

## 定向对照

| 用例 | 策略 222 | 策略 223 |
|---|---|---|
| 写入成功及跳过写入均传递 A 或均传递 B | 捕获寄存器未解析 | 同域通过，实际 A→B 跨域阻断 |
| 可达读取值和二态转换后的无效值都为零 | 捕获时钟为待审查的切换域 | 零值选中 B，恢复实际异步路径 |
| 二态读取或显式转换产生 B 与零值分支 | 捕获寄存器未解析，零条跨域路径 | 报告实际捕获路径、时钟切换边沿与无效地址 |
| 未转换的四态时钟产生 B 或 X | 捕获寄存器未解析，零条跨域路径 | 报告可达的采样路径，X 分支继续计入未解析覆盖 |
| 写入成功及跳过时选择不同的时钟 | 捕获寄存器未解析 | 保留实际切换路径和边沿风险 |
| 远端数据仅位于不可能的二值读写位置 | 报告虚假的 A→B 路径 | 移除虚假路径，直接读取仍报告无效地址 |
| 运行时地址由 A 域驱动并影响 B 域读取 | 报告地址跨域 | 保留地址跨域，并指出外层读取使用的 X/Z 地址 |
| 地址只能是 X 或 Z | 捕获寄存器未解析 | 保留 X/Z 阻断，零条数值地址路径 |
| 内层地址来源缺少驱动 | 捕获寄存器未解析，阻断验收 | 继续严格阻断 |

额外枚举四态查表输出的 16 种双值组合，用于直接读取和两个写入观察位。48 个用例、96 次控制输入赋值的可达数据来源和 X/Z 读取诊断均与独立枚举一致。原有存储器和打包切片回归也核对确定的 X 地址产生诊断且没有数据路径。

## macOS 构建和回归

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 离线构建 Release。全部 1,004 项 CTest 通过。

OpenCDC 0.96.1 DMG 通过镜像、应用签名和 SHA-256 校验。包内 CLI 和 Cocoa 应用均确认同域用例通过，异步用例中的 A→B 路径阻断验收。二者均为 arm64，最低部署目标为 macOS 15.0。

## 固定工程对照

策略 222 和 223 分别运行 109 个固定工程配置。两轮的时钟报告、CDC 路径、命令退出码和建议 SDC 一致，均报告 1,352 条未驱动依赖诊断。10 个配置共新增 49 条 `CDC-INDEX-NONBINARY` 警告，全部计入已有的无效读取验收项。严格验收的通过或失败结果一致。

新增诊断定位到 MiSTer 的存储器和查表、Corundum 的完成队列标签、BrianHG-DDR3 的像素格式查表以及 MiSTVGA 的调色板 RAM 等读取点。macOS 工程脚本中明确校验总警告数的 BrianHG 三个配置和 MiSTVGA 分别增加 6、5、12、2 条对应诊断。保留原有时钟、器件导入和路径断言。

更新后完整运行 SystemVerilog 工程脚本，65 项检查通过。VHDL 工程脚本的 49 项检查全部通过。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config "$build_dir/CPackConfig.cmake" -C Release -G DragNDrop
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
