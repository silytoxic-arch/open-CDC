# macOS 四态索引读取

以 `be353cf` 为基线，将 Strict CDC 更新至策略 219。四态 Verilog 位选的下标越界或确定含 X/Z 时，读取结果为 X。打包切片分别保留有效数据位和缺失位的 X。策略 218 在这些值经子模块端口进入精确比较时仍可能把捕获时钟当作待审查的切换域。 [IEEE 1800-2017 §11.5.1 位选和切片](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=280)

前端标明四态 Verilog 读取的填充值。常量证明区分可确定的 X 和缺少证明的值，并在每个输出位上比较范围内数据与越界填充。所有可能值一致时才把结果传入后续的精确比较。VHDL 读取沿用既有的边界核验。工程清单和报告结构沿用现有格式。

## 定向对照

| 用例 | 策略 218 | 策略 219 |
|---|---|---|
| 地址确定越界、地址含 X/Z、部分切片的填充位等于 X | 捕获域待审查，跨域关系未知 | 精确比较选中 B，报告 `top.launch` 到 `top.q` 的 A→B 异步路径 |
| 部分越界切片的有效位等于 1 | 捕获域待审查 | 保留有效位的值，追踪实际 B 时钟 |
| 运行时地址返回范围内的 X 或越界的 X | 捕获域待审查 | 两种结果一致，追踪跨域 |
| 将确定的 X 与 Z 比较 | 捕获域待审查 | 比较为假，选中 A，严格验收通过 |
| 比较结果可能切换，或下标来自未驱动连线 | 保留切换诊断和待审查路径 | 切换及覆盖诊断继续生效 |
| 越界读取直接进入时钟或寄存器数据端 | 报告范围诊断并阻断 | 保留范围诊断，直接作为时钟时仍标为未解析 |

精确比较得出固定结果后，路径分析只沿实际选中的时钟分支追踪。仅出现在该固定选择条件内的越界读取因此退出 CDC 依赖锥。直接进入时钟或数据依赖的同一读取继续产生范围阻断。

## macOS 构建和回归

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 离线构建 Release。全部 1,004 项 CTest 通过。

OpenCDC 0.96.1 DMG 通过镜像完整性、应用签名和 SHA-256 校验。包内 CLI 与 Cocoa 应用分别运行同域和异步用例，得到相同的严格验收结果。两个程序均为 arm64，最低部署目标为 macOS 15.0。

## 固定工程对照

策略 218 和 219 分别复跑 109 个固定工程配置。时钟报告、诊断、严格验收、退出码和建议 SDC 逐项一致。两轮均报告 1,352 条未驱动依赖诊断。

17 个配置的 IR 统计发生变化。明确具有 X 填充语义的 Verilog 读取与写入展开的内部读取使用不同的单元身份。逐个配置增加一到两个内部读取单元。SERV 的存储器在两版 IR 中可见同一地址计算，新版分别保留两个读取。Genesis 与 NESTang 的寄存器使能引用随临时编号更新。NESTang 的 49 条 CDC 路径均保留指纹、端点、条件、规则命中和源位置，其中 8 条路径更新了追踪链中的临时节点编号。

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
