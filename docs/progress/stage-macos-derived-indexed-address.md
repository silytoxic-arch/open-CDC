# macOS 派生下标的可达地址

以 `9803f62` 为基线，将 Strict CDC 更新至策略 221。策略 220 能在下标拼接中关联别名及直接反相，但可能把 `addr ^ 1'b1`、`addr == 1'b0` 或固定分支的条件表达式视为独立位。对于二位地址 `{addr, addr ^ 1'b1}`，实际只可能访问 1 和 2。把其余地址纳入分析会引入虚假的数据或时钟分支。 [IEEE 1800-2017 §11.4.5 相等运算](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=265) · [§11.4.8 按位运算](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=267)

读写分析沿物理驱动追踪固定操作数逻辑、可核验的单比特比较和条件表达式，并在同源地址位之间保留相同或反相关系。精确比较和二态转换可能将 X/Z 映射为 0 或 1，因此需要先核验原信号为二值再建立同源关系。实际独立的地址位及可达的越界地址继续参加分析。工程清单与报告结构沿用现有格式。

## 定向对照

| 用例 | 策略 220 | 策略 221 |
|---|---|---|
| XOR、XNOR、单比特比较、条件表达式和经子模块传递的固定操作数只选中 A | 包含虚假切换分支并阻断 | 实际采样时钟为 A，同域通过 |
| XOR 派生的两个可达地址都选中 B | 跨域关系待审查 | 追踪并阻断 `top.launch` 到 `top.q` 的 A→B 异步路径 |
| 远端数据仅位于不可达读取地址 | 报告 A→B 路径 | 仅保留可达的同域数据 |
| 动态写入无法命中被捕获位 | 报告来自远端写入数据的 A→B 路径 | 被捕获位保留原值，严格验收通过 |
| 动态写入能够命中被捕获位 | 报告 A→B 路径 | 同一真实 A→B 路径继续阻断 |
| 独立位、由可能为 X 的值产生的比较和转换结果、可达越界 | 保留切换或边界诊断 | 继续保留相应的待审查路径或边界阻断 |

## macOS 构建和回归

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 离线构建 Release。全部 1,004 项 CTest 通过。

OpenCDC 0.96.1 DMG 通过镜像、应用签名和 SHA-256 校验。包内 CLI 和 Cocoa 应用均通过同域用例，均阻断异步用例中的真实 A→B 路径。二者均为 arm64，最低部署目标为 macOS 15.0。

## 固定工程对照

策略 220 和 221 分别复跑 109 个固定工程配置。时钟报告、CDC 路径、诊断、验收、命令退出码和建议 SDC 逐项一致。两轮均报告 1,352 条未驱动依赖诊断。

SystemVerilog 工程脚本通过 65 项检查，VHDL 工程脚本通过 49 项检查。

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
