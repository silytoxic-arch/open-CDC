# 报告时序例外中待核验的时钟成员

基线为本地提交 `aaf5dd9`，OpenCDC 0.96.1、Strict CDC 策略 126。最小工程对 A 和推导出的 `clk_c` 使用 `PERIOD > 0` 筛选。A 有声明周期，`clk_c` 的周期未知。输出 q 由 A 驱动，路径例外适用于该输出。基线应用了已确认的 A，并且遗漏筛选不确定的诊断，Strict CDC 返回 0。

策略 127 记录时序例外中仍无法核验的筛选成员。诊断标明命令、选项、源位置与待确认时钟。Strict CDC 以 `unmatched-constraints` 阻断最小工程，返回 5。已确认的例外继续适用，`clk_c` 的潜在例外不会被应用。同一侧的其他查询确认该时钟时，成员资格明确，验收通过。

专项测试覆盖时序例外的部分成员确认、全不确定、筛选明确排除、另一路查询明确包含，以及时钟级 `-to`。同时核对仍适用的 A 例外和仍报告的 `clk_c` 输出跨域。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`，顶层 `a5gx_mistvga_top`，器件 Arria V `5AGXFB3H4F35C4`。临时项目保留原 HDL 和三份 SDC，并追加以下约束。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set launch [get_clocks {pci_clk clk_50} -filter {NAME == pci_clk || MASTER_CLOCK == clk_100}]
set_false_path -from $launch -to [get_clocks clk_100]
```

策略 127 在第二行报告 `clk_50` 的成员资格待核验。两版均因工程中其他既有问题退出 3，310 条寄存器跨域路径、零条输出跨域和完整 CDC 数据逐项一致。

固定 SystemVerilog 与 VHDL 语料的 109 个原始工程配置完成对比。诊断、时钟分析、CDC 报告、验收结果和建议 SDC 均与策略 126 一致。两版均报告 2,856 条 `CDC-UNDRIVEN`。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 构建启用警告即错误。本机 CTest 932 项全部通过。

只读挂载 DMG 后，使用包内命令行、Cocoa 界面与 HTML 报告复核六个专项场景。TGZ 完整解包后复核独立查询确认待核验时钟的场景。两个安装包均核对 arm64 架构、应用本地 ad hoc 签名及 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^cli\.strict_cdc_check$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-exception-uncertain-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/tcl-exception-uncertain-packages"
```
