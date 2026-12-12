# macOS Colorlight ECP5 整板原语

基线为 `0f92e61`，Strict CDC 策略为 263。`IB` 和 `DELAYG` 保留输入信号的逻辑依赖，物理传播时间留给 STA。`PDPW16KD` 建模 512 × 36 EBR 写入、四组九位字节使能、片选、1/2/4/9/18/36 位读取和可选输出寄存器。读写分属 `CLKW` 和 `CLKR`。复位只清除读取及输出寄存器。异步复位采用显式异步释放配置。未验证的其他释放模式、非法宽度以及非零或动态初始化会报错。全局 GSR、同址碰撞和布线时序仍需器件证据。 [ECP5 sysI/O 指南](https://www.latticesemi.com/api/document/download?id=50464#page=22) · [ECP5 高速 I/O 指南](https://www.latticesemi.com/-/media/LatticeSemi/Documents/ApplicationNotes/EH/FPGA-TN-02035-1-3-ECP5-ECP5-5G-HighSpeed-IO-Interface.ashx?document_id=50467#page=65) · [ECP5 存储器指南](https://www.latticesemi.com/-/media/LatticeSemi/Documents/ApplicationNotes/EH/FPGA-TN-02204-1-6-ECP5-and-ECP5-5G-Memory-Usage-Guide.ashx?document_id=50466#page=27)

原工程为 `bbawj/fpga-web` 的 `ed4bd598986f767e80843a0399f815a6d265e94e`，GPL-3.0。对照采用默认 `top`、`TCP_ECHO_EN=0`、`SYNTHESIS=1`、`DEBUG=1`，器件为 ECP5-25K、CABGA256、速度等级 7。继续使用上轮工程清单及原始 `pinout.lpf`。 [上游 RTL 和配置](https://github.com/bbawj/fpga-web/tree/ed4bd598986f767e80843a0399f815a6d265e94e) · [原始 LPF I/O 阶段记录](stage-macos-lpf-io-timing.md)

基线直接分析时有 10 处未识别原语，借助 `--blackbox-unknown` 才得到 108 条内部路径。本轮直接分析可解析全部 492 个寄存器，保留原有 108 条路径的指纹，并增加 12 条待核验路径。其中 4 条穿过 TCP 接收缓冲区的读写域，其余 8 条从 SPI 数据及就绪信号到 UART FIFO 的写侧。RGMII 数据与帧控制路径可追溯到物理输入位。仍缺少外部输入时钟归属，转发时钟时序也有原始 LPF 第 83、84 行的核验提示。严格验收保持阻断。

原语的 Icarus Verilog 13.0 仿真通过 176 项检查，涵盖六种读宽、字节掩码、片选、读使能、输出流水和两种局部复位模式。另用原始 Colorlight `ram_wrap.sv` 的综合与仿真分支比较 64 组输入。32 位直出与流水输出一致。综合分支的 16 位窄读在输出中包含物理 18 位字的校验位填充，仿真分支直接使用 16 位数据。按各自端口布局对照，192 项检查通过。这个差异保留在报告证据中，器件实测尚未确认窄读的应用层数据布局。 [固定上游 RAM 封装](https://github.com/bbawj/fpga-web/blob/ed4bd598986f767e80843a0399f815a6d265e94e/rtl/ram_wrap.sv)

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release 并启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[primitives],[lattice],[cdc],[clock],[constraints],[engine]'
build/bin/opencdc analyze colorlight.ocdc.json --quiet --require-clean --json colorlight.json
iverilog -g2012 -s tb -o ecp5.vvp ecp5-dut.sv ecp5-tb.sv
vvp ecp5.vvp
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 453 个用例和 7,971 条断言，包括 Verilog 与 VHDL 端口绑定、`IB` 时钟转发、`DELAYG` 数据依赖、PDPW16KD 跨域路径及初始化反例。CLI 对非零初始化返回 1，对仍需核验的 Colorlight 整板返回 5。

完整 CTest 通过 1,088 项。macOS arm64 安装包通过应用签名、磁盘映像与 SHA-256 校验。只读挂载后使用包内 CLI 核对整板分析和初始化拒绝，用 Cocoa 界面核对时钟矩阵及原工程后台导出。`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `207b333fce5552e6cfb0f5bc004372755881c9cfa8407a3cd52e6d478fdf7326`。

使用 `opencdc analyze <project> --quiet --require-clean --json <report> --suggest-sdc <sdc>` 对照 110 个固定工程配置。归一化运行时间和 Strict CDC 策略版本后，所有报告、诊断顺序、退出码和建议 SDC 均与基线一致。
