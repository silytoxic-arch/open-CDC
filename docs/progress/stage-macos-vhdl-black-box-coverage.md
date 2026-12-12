# macOS VHDL 黑盒覆盖和未知模块策略

VHDL 组件缺少实体、实体缺少架构或配置显式保持组件开放时，默认以黑盒继续分析其他设计。来自 VHDL 声明的端口方向继续用于边界分析。缺少声明时，记录直接连接的信号和实际位置编号，端口方向保持未知。桌面、HTML 和 JSON 显示实例及可见连接，已经记录的存储或定时输出跳过项可按黑盒实例查看。时钟域表也可追溯黑盒时钟的实例。黑盒内部和穿过黑盒的路径仍由严格验收报告为覆盖缺口。

显式 `unknownModules: error` 时，VHDL 和混合工程在发现没有实现的组件后停止在前端。可绑定的原生架构、其他语言实现和内置厂商模型继续优先参与解析。`--blackbox-unknown` 可为单次 CLI 分析覆盖项目选项。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，Release 构建启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
opencdc analyze "$project" --require-clean --quiet --json "$json" --html "$html"
```

- 基线在最小 VHDL 用例中漏报实例边界和时钟来源，显式错误模式仍进入 CDC。候选覆盖本地组件、无声明的直接实例、仅有实体声明的实例、Verilog 顶层中的 VHDL 实例、默认输入方向和开放配置。另核对了位置编号、厂商 BUFG 回退、项目选项覆盖以及桌面从报告跳到实例、源代码和跳过连接。
- Nexys A7-100T OOB 固定到 `ad719f27d37dea4a7af3224657f41f7c909b66d2`，顶层 `Nexys4DdrUserDemo`，器件 `xc7a100tcsg324-1`。使用原有 XDC、31 个 VHDL 源文件和 4 份 IP 配置。DDR 包装文件保留 Digilent 版权所有声明。完整工程在默认和错误模式下均与基线逐项一致，各报告 4 条 CDC 路径。 [原始板卡配置](https://github.com/Digilent/Nexys-A7-100T-OOB/blob/ad719f27d37dea4a7af3224657f41f7c909b66d2/project_info.tcl) · [DDR 源文件及版权声明](https://github.com/Digilent/Nexys-A7-100T-OOB/blob/ad719f27d37dea4a7af3224657f41f7c909b66d2/src/hdl/Ram2Ddr.vhd)
- 只在本地测试清单中省略 `ddr.xci`。默认模式保留原有 5 条 CDC 路径，为 `Inst_DDR` 补充 32 条边界记录、7 条既有跳过连接的归属和 1 个黑盒时钟来源。显式错误模式在进入 CDC 前返回 1。MultiBoot 的 Verilog 结果与前版本一致。
- 桌面会话的 1,101 项 CTest 串行全部通过，用时 66.18 秒。测试结束后无残留 OpenCDC 进程。
