# macOS 时钟输入采样

基线为 `b181a38`，Strict CDC 策略为 261。输入的有效延迟约束定义发起时钟及边沿。已声明或从寄存器时钟推断的物理输入时钟若也驱动数据，其两种跳变都作为发起边沿。约束选中一个端口的多个位时，分析只为实际匹配的物理位分配时钟。内部组合生成的时钟声明只作用于其目标，组合逻辑的上游数据输入仍按原有约束分析。用于异步复位的同一输入在无有效延迟约束时仍按外部复位执行释放检查。

原始 GW4302 REU 使用固定上游提交 `391c1f26c2505b70f76c73d130e8061e5d84b985`、LSE 的 `impl1` 配置、`REU` 顶层和 LCMXO2-640HC-4TG100C，保留原始 `REU.ldc` 与 `REU.lpf`。许可证及器件背景见 [MachXO2 ODDRXE 阶段记录](stage-macos-machxo2-oddrxe.md)。 [固定工程配置](https://github.com/garrettsworkshop/GW4302/blob/391c1f26c2505b70f76c73d130e8061e5d84b985/cpld/REU.ldf) · [原始 RAM 控制器](https://github.com/garrettsworkshop/GW4302/blob/391c1f26c2505b70f76c73d130e8061e5d84b985/cpld/RAM.v#L35-L39)

`REU.ramctrl.PHI2r[0]` 在 `C8M` 下降沿采样顶层输入 `PHI2`。基线跳过这条连接。当前报告新增一条路径，覆盖 `PHI2` 的两个发起边沿，因此该工程共有 23 条待核验跨域路径，未分配时钟域的输入由 7 个减少到 6 个。原有 22 条路径的指纹和判定均与基线一致。两个时钟的关系仍待确认。下一级寄存器使用相反边沿，首级也直接驱动组合边沿检测逻辑。CDC-002 报告只识别到一个同步级。原始约束的 122 ns、976 ns 和 56 个已解析寄存器均可在报告中核对。

最小用例分别检查两种采样跳变、同域寄存器、一个与两个发起边沿的时序例外、声明含多个端口位的时钟，以及共享总线中的未定时位。XDC 的宽泛 `set_input_delay` 集合继续排除物理时钟端口。

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[cdc],[clock],[constraints],[engine]'
build/bin/opencdc analyze REU.ldf --require-clean --json reu.json --html reu.html --suggest-sdc reu.sdc
iverilog -g2012 -s tb -o sampler.vvp sampler.v sampler-tb.v
vvp sampler.vvp
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

用 Icarus Verilog 13.0 从原始 `RAM.v` 提取 `PHI2r` 的采样与边沿检测语句，7 项仿真断言全部通过，核对了两种输入跳变与两个采样边沿。这组仿真在输入跳变与采样分开的条件下工作。板级时钟关系、亚稳态与恢复和移除时序仍由外部时序证据核验。

定向检查通过 381 个用例及 6,888 条断言。完整 CTest 通过 1,082 项。macOS arm64 安装包通过应用签名、磁盘映像校验及 SHA-256 校验。挂载后运行包内 CLI 与 Cocoa 界面，核对 REU 的新增路径、Strict CDC 阻断项、工程导出后重新打开以及后台报告导出。`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `daef9f2b91a15ccaeda76f0933da035bb7336e6a15198c449fef15794982aa1c`。

## 固定工程回归

使用 `opencdc analyze <project> --quiet --require-clean --json <report> --suggest-sdc <sdc>` 对照 110 个固定配置。归一化耗时和策略版本后，107 项完全一致。其余 3 项共新增 14 条待核验路径。将报告内的路径编号还原为指纹后，原有路径、同步结构与重汇聚引用逐项一致，异步复位连接计数也一致。全部配置的退出码和建议 SDC 与基线一致。

| 配置 | 路径数 | 新增来源 |
|---|---:|---|
| Liron 磁盘控制器 | 17 → 20 | `_devsel` 在 `fclk` 域用作数据和控制信号 |
| Tang Mega 138K Pro OV5640 | 7 → 10 | `cmos_vsync` 被视频时序逻辑采样 |
| Cam2DVI 网表 | 243 → 251 | `cmos_vsync` 被视频时序检查与帧缓冲逻辑采样 |
