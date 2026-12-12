# 停止时钟的依赖覆盖

基线为本地提交 `04f7eb4`，版本为 OpenCDC 0.96.1。复现工程中的固定二值时钟无法采样同步数据。基线仍记录三个缺少源时钟的连接、两个缺少目的时钟的连接和两个未验证的定时输出，还报告一个永远不会被采样的数据端口无驱动。

Strict CDC 策略 28 从依赖图中排除已确认停止的同步采样。只有无有效异步控制的停止寄存器输出才按静态处理。写使能关闭时，同步或异步复位仍可能改变输出。直接连接到 X/Z 的时钟报告为未解析，互补二值常量间的复用输出跟随选择端或其反相。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**878/878 项 CTest** 通过。缩减工程的三个覆盖表各保留一项与异步复位有关的记录，原先无驱动的数据输入无需采样，恒定时钟诊断仍阻断严格验收。另有回归覆盖 X 时钟和互补常量输入的时钟复用器。
- 比较了 **109 个固定工程配置**。8 个配置的覆盖或分析内容发生变化，全部验收通过状态保持一致。Template 和 Atari800 MiSTer 各移除 73 条无时钟源记录和 2 条无时钟目的端记录，四个 SURF 配置共移除 400 条无时钟源记录。逐条回查确认被移除的记录至少有一侧为固定二值时钟寄存器。两条 `CDC-UNDRIVEN` 来自停止的 HPS SDRAM 接口，语料总数从 2,860 降为 2,858。
- MiSTVGA 固定提交 `6de2899da398524183b22484d996498793a50589` 的当前 HDL 分析模型中，388 个寄存器由 X 时钟改列为未解析。因复位仍可能更新状态，报告中的无时钟域源从 266 增至 320。841 个寄存器归域、316 条 CDC 路径和严格验收退出码 3 保持一致。[MiSTVGA 原始 Avalon 时钟连接](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/fpga/a5gx/a5gx_mistvga_top.sv#L265)
- ao486 MiSTer 固定提交 `628ddbcb101f836812981b06367b5080161fad4f` 的三个 UART 实例共新增 12 条数据跨域违规路径。源寄存器是 `D_RDY`、`Parity_ER`、`Frame_ER` 和 `Break_ITR`。源代码中的异步复位可在写使能关闭时更新这些输出。按路径指纹核对，既有 1,523 条路径的分析内容一致，其序号和跨路径引用随新路径重排。严格验收仍阻断。[ao486 UART 状态寄存器](https://github.com/MiSTer-devel/ao486_MiSTer/blob/628ddbcb101f836812981b06367b5080161fad4f/rtl/soc/uart/gh_uart_Rx_8bit.vhd#L118)
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。包内 CLI 与本机构建逐字节一致，DMG 应用通过临时签名校验。Cocoa 应用与包内 CLI 对四个正反用例给出一致的验收结果。Cam2DVI 默认 60 Hz 配置与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/inactive-clock-packages"
```
