# 降低宽总线联合时序例外的检查耗时

基线为本地提交 `ed6ecef`，OpenCDC 0.96.1、Strict CDC 策略 96。逐位拆分的时序例外会让每个目的位重复扫描同一批约束。组合逻辑把许多源位送到同一个目的位时，检查源端也会重复扫描。

分析先尝试覆盖第一个实际目的位，随后对稀疏的目的位和源位选择器按位索引。覆盖大量位的选择器按需查询，以控制额外内存。索引仍按相关时钟对、实际数据依赖和 setup、hold 的检查范围使用。多条约束共同覆盖路径时，备注和豁免行为沿用策略 96。

## 本地 macOS 验证

- 新增两种回归范围。整组时钟或整条目的寄存器覆盖 setup，逐位约束覆盖 hold。两种均识别完整覆盖。36 个固定种子生成的组合依赖用例逐个与独立覆盖矩阵和基线报告对照，其中 18 个完整覆盖。
- 对输入端口的交错位分别指定 A、B 域并在 B 域采样归约结果。逐位例外覆盖所有 A 域输入位时，路径按异步分析。少覆盖一个 A 域输入位时，路径关系保持未知。两种的 JSON 结果均与基线一致。
- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，925 项 CTest 全部通过。
- 固定 SystemVerilog 和 VHDL 语料的 109 个工程配置完成对比。时钟模型、CDC、诊断、严格验收及建议 SDC 均与基线一致。对比用两路并发，每份临时 JSON 读取后即释放，SNES 工程也完成校验。
- DMG 与 tar.gz 中的 CLI 同本机构建逐字节核验。挂载镜像后，六种约束范围用例的 CLI、HTML 和 Cocoa GUI 通过专项检查。包内 CLI 的时钟模型、CDC 和严格验收均与本机构建一致。应用使用本地 ad hoc 签名，两个包均通过 SHA-256 校验。

## 宽总线实测

按目的位拆分的工程将总线逐位送到目的寄存器，以发射时钟限定各目的位。按源位拆分的工程在目的寄存器采样整条源总线的 XOR 归约，以逐位例外限定各源位。语料和打包任务结束后，每个工程用基线和候选 CLI 各运行三次，取 CDC 阶段中位数。所有定向报告均保留一条完全覆盖的聚合路径，时钟、诊断和严格验收结果逐项相同。

| 位数 | 例外范围 | 基线 CDC | 优化后 CDC |
| --- | --- | --- | --- |
| 4,096 | 按目的位 | 0.035 秒 | 0.002 秒 |
| 4,096 | 按源位 | 0.017 秒 | 0.002 秒 |
| 16,384 | 按目的位 | 0.549 秒 | 0.011 秒 |
| 16,384 | 按源位 | 0.243 秒 | 0.008 秒 |

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/indexed-exceptions-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/indexed-exceptions-packages"
```
