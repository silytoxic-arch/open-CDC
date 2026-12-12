# macOS Tcl 时钟名称重绑定核验

以本地提交 `e2b1fc6` 和 Strict CDC 策略 243 为基线。Tcl 可把时钟对象转换为文本，保存后用作互斥分组或条件参数。旧版可能在虚拟时钟变为物理时钟、同名声明增加目标或物理时钟更名后，继续按过期的名称关系应用约束。对已确认的物理时钟集合，`get_object_info -name` 还可能返回内部查询标签。

策略 244 核对 `get_clock_info -name`、`get_object_info -name`、`get_node_info -name` 和 `query_collection` 输出的名称。`get_object_info -name` 及 `get_node_info -name` 使用集合中确认的时钟成员。显式声明名称按最终声明的完整目标集合核验，目标顺序无关。推断时钟按物理来源及最终显示名核验。名称失效时，OpenCDC 重新执行受影响的约束，将原查询延期并报告 `CON-TCL-DEFERRED-CLOCK-PROPERTY`。组合的名称查询会保留延期状态，`llength` 等命令可以识别结果长度尚未确定。保留为对象的时钟集合继续依据其身份和端点证据解析。

| 定向用例 | 策略 243 | 策略 244 |
|---|---|---|
| 先读取虚拟时钟名称，再对同名时钟绑定寄存器输出 | 互斥分组生效，0 条跨域路径 | 延期旧名称，保留 1 条跨域路径 |
| 同名时钟在保留原目标的同时增加一个目标 | 旧名称应用于新增目标 | 延期旧名称，保留跨域路径 |
| 仅调整目标顺序或修改同源时钟周期 | 保留互斥分组 | 保留互斥分组 |
| 从物理时钟集合取名称 | 可能返回查询标签 | 返回真实的时钟名称 |
| 已确认的 BUFR 推断时钟显示名被虚拟声明占用 | 旧名称触发输出假路径 | 旧名称延期，后缀为 `#2` 的物理时钟恢复 1 条输出跨域路径 |
| ADI 双路 RMII 的 RX 时钟更名 | 2 条测试跨域路径 | 4 条测试跨域路径 |

RMII 对照沿用 [寄存器时钟周期阶段记录](stage-macos-register-clock-period.md) 的 ADI 固定提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`、原始转换器 RTL 和重建封装。复现脚本让旧名称的读数控制一个指向最终名称的互斥分组，然后在同一寄存器输出上执行 40 ns 时钟更名。在默认未知关系策略下恢复的封装测试路径为 `launch_a → receive_b` 和 `launch_b → receive_a`。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[clock],[constraints]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 160 个用例及 2,126 条断言。最终构建的完整 CTest 通过 1,042 项，用时 44.14 秒。CLI 回归覆盖单值和多值名称、带空格的名称、声明目标增加和重排、推断名称冲突及组合查询的延期长度。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过 17 个定向用例。200 时钟 JSON 对照、800 时钟关系矩阵和后台报表导出均通过。镜像完整性、应用签名和 SHA-256 均通过校验。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板网表。排除运行时间、启动时间和验收策略版本后，110 项的退出码、完整 JSON、诊断顺序及建议 SDC 均与基线一致。

DMG 的 SHA-256 为 `c124177e6db2edf02303eeec1c0751150c92175ccecc7d4302f13095cb99e61d`。
