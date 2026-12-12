# 合并确认同一时钟的查询端点

基线为本地提交 `3993d61`，OpenCDC 0.96.1、Strict CDC 策略 123。最小工程用两个寄存器引脚查询同一个时钟。第二个选择器的成员被去重，其空结果仍传给时钟分组。命令行收到 `CON-UNMATCHED`，严格验收返回 5。相同集合直接用于端口延时时，基线还会误判为选择了多个参考时钟。

策略 124 把确认同一时钟的物理端点合入首个成员。已匹配的重复选择器从结果中移除。筛选后确实为空的查询继续报告未匹配。端点合并使用哈希索引和顺序列表保留第一次出现的顺序，属性合并仍只保留一致的值。回归覆盖分组、I/O 延时、false path、厂商模型和真正空集合。此前验证过的失效分组仍保留所有匹配引脚。

## 解析耗时

用 Release 约束库直接调用 `parseSdc`，模拟同一个主时钟连接到 2,000、8,000 和 32,000 个不同端点。分别查询一个向量、多个独立引脚和经过名称筛选的多个引脚。每格是五次解析的中位数，单位为毫秒。测量范围为约束读取，另外核对时钟成员数和端点顺序。

| 查询 | 2,000 基线 → 当前 | 8,000 基线 → 当前 | 32,000 基线 → 当前 |
| --- | ---: | ---: | ---: |
| 单一向量 | 1.84 → 0.16 | 29.32 → 0.56 | 439.98 → 1.75 |
| 独立引脚 | 6.09 → 1.44 | 82.09 → 6.92 | 1,239.71 → 26.65 |
| 独立引脚加名称筛选 | 5.16 → 0.65 | 78.49 → 3.14 | 1,238.74 → 13.52 |

各规模均保留了一个时钟及全部端点。32,000 个独立引脚的分组从 32,000 个选择器变为 1 个。复现程序保存在本地构建目录的 `clock-endpoint-scaling-repro/endpoint-bench.cpp`。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`，器件 Arria V `5AGXFB3H4F35C4`。临时副本保留原 HDL 和三份 SDC，并在最后追加以下约束。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set saved [get_clocks -of_objects [get_ports clkin_50_top] -of_objects [get_pins {u_dvi_tx_top|fabric_clk}]]
set_clock_groups -asynchronous -group $saved -group [get_clocks pci_clk]
```

两个端点都选中 `clk_50`。新版移除追加约束第 2 行的误报，时钟分析和 310 条寄存器跨域路径逐项一致。两版退出码均为 3。

固定 SystemVerilog 和 VHDL 语料的 109 个原始工程配置完成对比。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 123 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建，本机完整 CTest 932 项全部通过。

挂载只读 DMG，使用包内 CLI 与原生 Cocoa 界面复核五个专项用例。完整解压 TGZ 后再次运行 CLI 和 Cocoa 界面，复测可用于 I/O 延时的单一时钟集合。两个安装包均核对 arm64 架构、应用的本地 ad hoc 签名及 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/clock-endpoint-scaling-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/clock-endpoint-scaling-packages"
```
