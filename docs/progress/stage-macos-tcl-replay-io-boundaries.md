# macOS Tcl 重读后的 I/O 时序边界

以本地提交 `da20dae` 和 Strict CDC 策略 247 为基线。Tcl 读取的时钟属性失效时，重读可以撤销先前有效的 `set_input_delay` 或 `set_output_delay`。旧版报告了 Tcl 属性和条件待核验，却可能省略具体失去时序约束的端口。

策略 248 从被放弃的约束求值中保留实际生效的端口位、最小或最大延迟、数据上升或下降沿及参考时钟名称。最终时钟模型按相同规则核对端口延迟替换、Quartus 输出的最小和最大延迟补用，以及覆盖目标端口的假路径。最终缺口由 `CON-TCL-DEFERRED-IO-DELAY` 报告，并定位到原声明。CDC 建域继续使用最终解析的时序声明。

每条诊断统计原声明下所有受影响的端口位，并在备注中列出最多五个位的具体时序缺口。

| 定向用例 | 策略 247 | 策略 248 |
|---|---|---|
| 撤销输入的下降沿最小延迟 | Tcl 条件待核验，缺少输入边界证据 | 定位输入端口、`min-fall` 和旧参考时钟 |
| 撤销输出的最大延迟，只恢复上升沿 | 只检查最终上升沿 | 继续检查上升沿，同时报告缺失的 `max-fall` |
| 有效的另一参考时钟替换同一延迟 | 最终约束生效 | 最终约束覆盖原时序项 |
| 原延迟已在试读中被替换，或最终端口有覆盖该检查的假路径 | 最终约束生效 | 依据最终覆盖确认边界 |
| Quartus 标记输出最大上升沿，重读后撤销该延迟 | 缺少具体端口的提示 | 同时记录缺失的 `min-rise` 和 `max-rise` |
| Gowin Cam2DVI 对两个数据位声明最大输出延迟，重读后只恢复一位 | 报告仍受约束的一位 | 保留有效输出跨域，并定位另一位已失去的最大延迟 |

Gowin 对照沿用 [Cam2DVI 范围记录](stage-macos-scoped-clock-exception-assume-sync.md) 的 Sipeed 提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`、DVI TX 网表和 `cam2dvi_tx` 封装，保留语料中的异步时钟配置及输入延迟。附加脚本用虚拟时钟的旧周期为 `data_p[0]` 和 `data_p[1]` 声明参考 `pixel` 的最大输出延迟。重读后 `data_p[1]` 有有效替换，`data_p[0]` 报告最大延迟的两个数据边沿均缺失。六条内部跨域路径继续出现。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[clock],[constraints]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 160 个用例及 2,126 条断言。

完整 CTest 通过 1,042 项，用时 35.41 秒。CLI 回归覆盖输入和输出的部分恢复、延迟替换、假路径的建立与保持范围、Quartus 输出延迟补用和 XDC 输入端口成为时钟的情况。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过 16 个用例。200 时钟 JSON 对照、800 时钟关系矩阵和后台报表导出均通过。镜像完整性、应用签名和 SHA-256 均通过校验。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板网表。排除运行时间、启动时间和验收策略版本后，110 项的退出码、完整 JSON、诊断顺序及建议 SDC 均与基线一致。

DMG 的 SHA-256 为 `d2e1ce6945424356e864132f21c62dbd6f0e108bcc3c1edfeff30d98ba0ebdc4`。
