# macOS Tcl 时钟对象的文本插值

以本地提交 `cd395b6` 和 Strict CDC 策略 244 为基线。此前 Tcl 把时钟对象嵌入带前缀的字符串，或直接用于条件、数组索引或正则时，解释器可能读取内部选择器文本并丢失对象身份。相邻的两个替换也可能被误作两个对象。后置时钟声明因此能让旧值建立屏蔽真实跨域路径的互斥分组。

策略 245 在文本求值时从已确认的集合成员生成时钟名称，并复用 [名称绑定复核](stage-macos-clock-name-rebind.md)。晚到的声明使名称过期时，相关条件保持待核验。相邻替换按 Tcl 规则拼接为一个字符串。已知的 Tcl 列表保留元素边界，完整单词中的一次变量替换或命令替换继续保留对象身份。无法确认成员或表示列表边界时，文本求值延期并留下诊断。

| 定向用例 | 策略 244 | 策略 245 |
|---|---|---|
| 变量插值、条件比较、数组索引或正则读取虚拟时钟，后置声明将它绑定到物理信号 | 旧文本触发互斥，0 条跨域路径 | 文本延期，保留 1 条跨域路径 |
| 相邻的 `Q` 与 `X` 时钟对象出现在一个 Tcl 单词 | 作为两个对象分组 | 形成单个文本 `QX`，保留原本被遮蔽的跨域路径 |
| 通配选择器 `Q*` 已确认只有一个时钟 `Q` | 插值仍返回模式 `Q*` | 输出实际成员名称，条件按预期执行 |
| BUFR 推断时钟的显示名被后置声明占用 | 插值条件仍应用输出假路径 | 恢复 1 条输出跨域路径 |
| ADI 双路 RMII 的 RX 时钟名称变更 | 2 条测试跨域路径 | 4 条测试跨域路径 |

RMII 对照沿用 [寄存器时钟周期阶段记录](stage-macos-register-clock-period.md) 的 ADI 提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f`、转换器 RTL 和重建封装。复现脚本插值一路 RX 时钟的对象名称，按原名称决定互斥分组，随后在同一寄存器输出上将 40 ns 时钟更名。在默认未知关系策略下恢复的封装测试路径为 `launch_a → receive_b` 和 `launch_b → receive_a`。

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

完整 CTest 通过 1,042 项，用时 34.81 秒。CLI 回归覆盖前缀插值、相邻变量、通配选择、数组索引、正则、列表边界以及已在插值前失效的时钟对象。

只读挂载 `OpenCDC-0.96.1-macos-arm64.dmg` 后，包内 CLI、JSON、HTML 和 Cocoa 桌面应用通过 16 个定向用例。200 时钟 JSON 对照、800 时钟关系矩阵和后台报表导出均通过。镜像完整性、应用签名和 SHA-256 均通过校验。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板网表。排除运行时间、启动时间和验收策略版本后，110 项的退出码、完整 JSON、诊断顺序及建议 SDC 均与基线一致。

DMG 的 SHA-256 为 `246335089a35078a55eef4b1b30d7d77e0cccaab371482d22e0b1016e884b25b`。
