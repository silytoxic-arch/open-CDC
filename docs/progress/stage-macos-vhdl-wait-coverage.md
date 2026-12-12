# macOS VHDL 等待语句覆盖

基线为 `370849a`，候选为 OpenCDC 0.96.1、Strict CDC 策略 185。VHDL 前端在无法建模的等待语句处发出告警并退出相关进程的驱动提取。该告警进入 CLI 和桌面的 `analysis-warnings` 阻断项。进程中的直接等待使用 `VHDL-TESTBENCH`，可达分支、循环或被调用过程中的等待使用 `VHDL-WAIT`。

首条语句是可识别边沿的 `wait until`，且无超时或显式敏感列表时，仍推导寄存器和使能。组合进程末尾无条件的 `wait on` 仍作为敏感列表处理。常量条件剪去的分支和综合指令排除的仿真代码继续适用现有规则。只包含裸 `wait;` 的空闲进程没有驱动。带赋值的单次执行进程、包含超时的等待和多次等待需要仿真时间语义，当前前端报告分析缺口。 [Vivado Synthesis UG901](https://docs.amd.com/api/khub/documents/BVyU4QNYydy6jEUuTgPRaQ/content#page=195)

## 最小复现

复现工程给同一输出设置正常的时钟驱动和一个定时驱动。基线保留一个寄存器、把定时驱动省略为信息诊断，Strict CDC 返回 0。候选保留正常寄存器并在实际等待位置发出告警，Strict CDC 返回 5。带超时的边沿等待和包含等待的过程调用在基线还会产生额外寄存器。候选也会阻断这两项，并且只保留正常寄存器。

| 用例 | 基线退出码 | 候选退出码 |
|---|---:|---:|
| 定时进程写入已有正常驱动的输出 | 0 | 5 |
| 时钟边沿等待带超时 | 0 | 5 |
| 同一进程两次等待 | 5 | 5 |
| 单次赋值后永久挂起 | 0 | 5 |
| 动态条件分支中的等待 | 0 | 5 |
| 信号输出参数在被调用过程中等待 | 0 | 5 |
| 受支持的边沿、末尾敏感列表、空闲进程和排除的仿真进程 | 0 | 0 |

CLI 夹具检查 JSON 的告警和寄存器数量、HTML 的阻断原因，并用 IR 检查正例确实保留寄存器和组合赋值。

## 原始工程

复查 Corundum `1ca0151b97af85aa5dd306d74b6bcec65904d2ce` 的 ZCU106 PCIe 配置，顶层 `fpga`，器件 `xczu7ev-ffvc1156-2-e`，使用原始 Makefile 中的源文件和 XDC。板卡顶层的 `core_inst` 省略接收 LFC 和 PFC 请求输入，相关未驱动告警保留。 [Corundum 许可](https://github.com/corundum/corundum/blob/1ca0151b97af85aa5dd306d74b6bcec65904d2ce/LICENSE) · [ZCU106 源码](https://github.com/corundum/corundum/blob/1ca0151b97af85aa5dd306d74b6bcec65904d2ce/fpga/mqnic/ZCU106/fpga_pcie/rtl/fpga_core.v#L970)

复查 SURF `f0b5e3a7b5ab191be1cb5f4453e418299181c9d8` 的 PGP3 GTH 核，顶层 `Pgp3GthUs`，10G IP 配置器件为 `xcku15p-ffva1156-2`，开启 PGP 监控和 DRP，采用原始 VHDL 与 XCI 以及本地 `pgp3_core.sdc`。监控模块的发送 `disable` 以及接收模块的 `linkDown`、`linkError` 在这些输出记录的赋值中均缺失，相关未驱动告警保留。 [SURF 许可](https://github.com/slaclab/surf/blob/f0b5e3a7b5ab191be1cb5f4453e418299181c9d8/LICENSE.txt) · [发送记录输出](https://github.com/slaclab/surf/blob/f0b5e3a7b5ab191be1cb5f4453e418299181c9d8/protocols/pgp/pgp3/core/rtl/Pgp3AxiL.vhd#L557) · [接收记录输出](https://github.com/slaclab/surf/blob/f0b5e3a7b5ab191be1cb5f4453e418299181c9d8/protocols/pgp/pgp3/core/rtl/Pgp3Rx.vhd#L205)

109 个固定配置的基线和候选对照中，诊断、CDC 路径、时钟分析、建议 SDC 和严格验收结论一致。未驱动告警的数量均为 1,353 条。等待语句漏检的变化由独立夹具验证。

## macOS 构建与测试

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，构建 Release 并启用警告即错误。全量 CTest 的首轮并行执行遇到工作盘空间不足，确认临时产物清理后，将安装冒烟和其余测试分开执行。995 项功能回归及单独的安装冒烟均通过。

安装冒烟还复现了 Qt 框架的递归签名错误。改为逐个签署保留的框架和插件，最后签署应用包。安装测试用 `codesign --verify --deep --strict` 核查最终签名。签名使用本机 ad hoc 身份。 [Apple macOS 代码签名技术说明](https://developer.apple.com/library/archive/technotes/tn2206/)

原始 SystemVerilog 和 VHDL 语料脚本均返回 0，分别记录 65 项和 49 项通过，含 Gowin 专项检查和 43 个 XCI 模型检查。

CPack 在临时 RAM 卷生成 DMG，以避开工作盘空间不足。从已验证的 DMG 内打包同一份签名目录生成 TAR.GZ。两份产物均通过 SHA-256、应用签名、arm64 架构、系统 Tcl 链接和运行检查。两份包的 CLI 和桌面应用均通过等待语句正例，并在反例上报告 `analysis-warnings`。桌面还通过消息搜索、最大延时和取消冒烟。可执行文件的最低部署目标为 macOS 15.0，运行验证使用本机 macOS 15.3.1。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8
cmake --build "$build_dir" --config Release --parallel 5
ctest --test-dir "$build_dir" -C Release --output-on-failure --no-tests=error --parallel 5 -E '^package\.install_smoke$'
ctest --test-dir "$build_dir" -C Release --output-on-failure --no-tests=error -R '^package\.install_smoke$'
GIT_ALLOW_PROTOCOL=file bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
GIT_ALLOW_PROTOCOL=file bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
