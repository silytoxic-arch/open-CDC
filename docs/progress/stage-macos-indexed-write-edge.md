# macOS packed 切片写入边界

以 `5e9af76` 为基线，将 Strict CDC 更新至策略 215。部分超出声明范围的 packed 写入仍会更新范围内的位，完全越界的写入没有效果。策略 214 的动态写入只接收完整落在向量内的窗口，遗漏了可能由合法重叠位产生的跨域。对于某些窄的无符号地址，先按原位宽计算 `+:` 或 `-:` 偏移也会使地址回绕。[IEEE 1800-2017 §11.5.1](https://fpga.mit.edu/6205/_static/F25/documentation/1800-2017.pdf#page=281)

packed 写入按实际重叠区间保留 RHS 位的位置，供常量折叠、固定写入和动态 CDC 依赖计算复用。地址偏移在比对声明边界时应用。静态切片和端口连接保留各自完整的 RHS 位序，再丢弃范围外的目标位。VHDL 和非 packed 写入仍按各自的完整范围处理。

## 定向对照

| 用例 | 策略 214 | 策略 215 |
|---|---|---|
| 动态或固定的高端部分越界写入 | 漏检跨域并通过验收 | 报告一条 A→B 跨域 |
| `-:` 写入的低端部分越界 | 漏检范围内的 RHS 位 | 报告实际的 A→B 跨域 |
| 观察高端与实际写入无关的位 | 窄地址回绕产生一条误报 | 同域验收通过 |
| 升序向量的 `+:` 写入 | 丢失有效的高下标位 | 报告实际的 A→B 跨域 |
| 两级动态下标、静态拼接和静态输出端口 | 标为未支持，未报告这条跨域 | 恢复实际跨域。静态越界仍保留前端诊断 |
| 完全越界的写入 | 保留原值 | 同一用例继续通过 |

IR 回归核对从窗口高端和低端截取的数据位、宽于基值的替换窗口，以及升降序、符号、跨步和固定地址偏移下的可达性。

原有的最高位切片测试在地址指向最高位时仍会写入该位，更新后按一条真实跨域阻断验收。原有的双动态下标提取测试增加了对内层切片和外层字写回结果的核对。

## macOS 构建和回归

在 macOS 15.3.1 arm64 上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 完成离线 Release 构建。全部 1,002 项 CTest 通过。

OpenCDC 0.96.1 DMG 通过镜像、应用签名和 SHA-256 校验。包内 CLI 和 Cocoa 应用均通过完全越界的对照用例，并在部分越界时报告实际的 A 到 B 异步路径。两个程序的最低部署目标均为 macOS 15.0。

## 固定工程对照

使用策略 214 和 215 本地复跑 109 个固定工程配置。时钟报告、CDC 路径、严格验收、命令退出码和建议 SDC 一致。两轮均报告 1,352 条未驱动依赖诊断。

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
