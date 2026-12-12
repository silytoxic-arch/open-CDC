# macOS 打包二态转换

以 `c4cff9f` 为基线，将 Strict CDC 更新至策略 218。SystemVerilog 对打包表达式执行二态转换时，按位将 X/Z 转为 0。转换出现在拼接之后时，策略 217 的时钟分析仍可能把拼接内的越界读取判为未知，跳过实际捕获端。 [IEEE 1800-2017 §6.11.2 二态转换](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=105) · [§11.5.1 bit-select](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=280)

分析逐位沿连线和实例端口查找动态读取。在转换后的位上应用零填充，同时按实际地址保留范围内的候选。被独立观测的原始读取继续使用其声明类型。读取直接进入时钟或数据依赖时，范围问题仍进入严格验收。未驱动下标继续作为覆盖缺口报告。工程清单和 JSON 报告结构沿用现有格式。

## 定向对照

| 用例 | 策略 217 | 策略 218 |
|---|---|---|
| 拼接的越界读取转换为零，后续查表选中 A 时钟 | 捕获寄存器未解析 | 同域，严格验收通过 |
| 直接拼接、经命名连线拼接、跨实例端口显式转换 | 捕获寄存器未解析，零条跨域路径 | 零值选中 B，报告并阻断 `top.launch` 到 `top.q` 的 A→B 异步跨域 |
| 部分切片的越界位或确定含 X 的下标 | 捕获寄存器未解析 | 经过转换按零值恢复实际 A→B 跨域 |
| 直接驱动时钟的读取可选 B 或越界值 | 保留跨域及切换诊断，捕获寄存器仍列为未解析 | 按 B 和零值追踪物理捕获域，保留越界、切换边沿及 CDC 待审查项 |
| 越界读取直接进入数据端 | 零条跨域路径，越界阻断 | 保留越界阻断 |
| 拼接的相邻位承载实际数据或下标来自未驱动连线 | 相邻位保留 A→B 路径，未驱动下标阻断 | 两个用例继续严格阻断 |

在可选 B 或零值的时钟输出上声明生成时钟，两版均保留未经验证的切换边沿诊断，并将该生成时钟与 A、B 的关系保留为未知。

## macOS 构建和回归

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 离线构建 Release。全部 1,004 项 CTest 通过。

OpenCDC 0.96.1 DMG 通过镜像完整性、应用签名和 SHA-256 校验。挂载后直接运行包内 CLI 与 Cocoa 应用，两者均通过同域用例，并在异步用例中阻断一条 A→B 路径。两者均为 arm64，最低部署目标为 macOS 15.0。

## 固定工程对照

策略 217 和 218 分别复跑 109 个固定工程配置。时钟报告、CDC 路径、诊断、严格验收、命令退出码与建议 SDC 一致。两轮均报告 1,352 条未驱动依赖诊断。

SystemVerilog 工程脚本通过 65 项检查，VHDL 工程脚本通过 49 项检查。两套脚本的既有断言全部通过。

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
