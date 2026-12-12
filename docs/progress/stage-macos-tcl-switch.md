# macOS Tcl switch 约束分支

以本地提交 `2ebdf03` 和 Strict CDC 策略 236 为基线。旧版跳过 `switch`。在定向用例中，脚本因此继续使用已经失效的模式值，将两个时钟标为互斥并隐藏 `top.launch → top.q`。基线退出码为 5，报告中有未支持命令诊断和零条跨域路径。系统 Tcl 8.5.9 选中更新模式的分支，互斥声明没有执行。策略 237 同样恢复未知时钟关系和该跨域路径，严格检查仍返回 5。

新版支持 Tcl 的精确、通配和正则选择、大小写选项、首个匹配、末尾默认分支、共用分支体以及正则捕获变量。系统 Tcl 负责选择分支，其临时解释器只运行产生分支编号的固定脚本。选中的约束体由 OpenCDC 执行，结果类型、循环控制和过程返回随当前约束解释器传播。对于直接提供的花括号分支列表，报告以所选分支在列表中的位置为起点。[Tcl switch 手册](https://www.tcl-lang.org/man/tcl8.6/TclCmd/switch.htm)

非法列表和正则按 Tcl 错误传播，外层 `catch` 可读取实际错误。用于选择分支的命令或操作数无法解析时，会给出待核验诊断并结束当前约束脚本及其 `source` 调用链。受影响的共享 Tcl 绑定保持待核验，后续约束文件仍能应用独立于这些绑定的时钟声明。

## ADI CN0506 ZedBoard 约束

固定上游提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`，ZedBoard 器件为 `xc7z020clg484-1`，原始 `system_constr.tcl` 标明 ADIBSD。逐项提供 `INTF_CFG` 的 MII、RGMII 和 RMII 配置。OpenCDC 用原始各版本的 `system_top` 端口声明组成最小设计。独立 Tcl 参考用桩实现 Vivado 的对象查询和 `create_clock` 记录。基线三种配置均在 `switch` 处跳过时钟声明。[原始 CN0506 约束](https://github.com/analogdevicesinc/hdl/blob/c9a501d87a420d2e28aa9d931557bdb4122f3c4f/projects/cn0506/zed/system_constr.tcl#L61)

| 接口 | 系统 Tcl 声明 | OpenCDC 缩减设计结果 |
|---|---:|---|
| MII | 4 | 4 个 40 ns 时钟，收发名称与原始端口一致 |
| RGMII | 3 | 3 个 8 ns 时钟，两路接收时钟与差分参考端口一致 |
| RMII | 6 | 2 个 20 ns 端口参考时钟一致，4 个生成网表引脚在缩减设计中各有一条未解析诊断 |

RMII 的内部时钟连接及整板 CDC 仍需生成的 Vivado 网表验证。

## 本机回归

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release 并启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[constraints]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向约束回归通过 137 个用例及 1,832 条断言。完整 CTest 通过 1,037 项，随最终包复跑用时 32.89 秒。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 重跑 SystemVerilog 和 VHDL 回归脚本的 109 个固定工程配置及 Cam2DVI 整板网表。排除运行时间和策略版本后，110 项的退出码、完整 JSON、诊断顺序和建议 SDC 都与基线一致。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI 和 Cocoa 桌面应用通过 9 个定向用例，与系统 Tcl 对照实际互斥调用。JSON 和 HTML 保留未知时钟关系、跨域端点及适用诊断。包内还通过 200 时钟 JSON 对照、800 时钟矩阵和后台报表导出。镜像校验、签名检查和 SHA-256 均通过，包内 CLI 和桌面程序均为 arm64，最低部署目标为 macOS 15.0。

DMG 的 SHA-256 为 `1f5fad7caeb0dc26f00a937ca6b57ffbfb46ab01b3072de8534660d28f0145a5`。
