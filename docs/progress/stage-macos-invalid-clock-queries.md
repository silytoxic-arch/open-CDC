# macOS 失败的时钟查询与 SDC 建议

基线为本地提交 `7b87805`。当 `get_clocks` 使用当前不支持的筛选属性时，旧版报告警告并返回空集合。直接把结果用于分组会留下一个空成员，导出器随后仍会生成新的异步分组。经过 Tcl 变量和 `llength` 使用时，同样的结果还可能触发空集合回退分支。复现工程中的回退分支把时钟 A 和 B 声明为物理互斥，使一条从 A 到 B 的分频域的跨域路径消失。

对不支持的筛选属性、非法筛选表达式、无效正则、无效选项以及将时钟名称模式与 `-of_objects` 混用的查询，保留原有诊断，并向后续 Tcl 或约束传递未解析值。建议 SDC 暂缓导出生成时钟和异步分组，独立的输入时钟仍可建议。Strict CDC 策略更新为 250。

## 回读对照

| 输入 | 基线 | 修复后 |
|---|---|---|
| 失败查询直接用于时钟分组 | 输出新的异步分组建议 | 分组待核验，回读保留两条未知跨域路径 |
| 失败查询进入 `llength` 回退分支 | 物理互斥分组生效，只报告一条跨域路径 | 条件待核验，回读保留两条未知跨域路径 |
| 合法筛选且无匹配 | 有效空集合，正确执行回退分支 | 保留空集合、约束和回退行为 |
| 失败查询用于输出延迟时钟 | 空引用被报告为语法错误 | 报告未解析的 Tcl 操作数，严格检查依然拒绝通过 |

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 195 个用例及 3,670 条断言。

完整 CTest 通过 1,065 项，用时 35.72 秒。独立的 Quartus 方言复现也保留两条未知跨域路径，并报告未解析的 Tcl 约束。

只读挂载 DMG 后，包内 CLI 的失败查询、合法空集合、HTML 和建议 SDC 回读对照均通过。Cocoa 后台导出、200 时钟 JSON 和 800 时钟矩阵通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `b4e5aa3219283b26dcb8b599381bcfeed26be03fbb0b0232f137fbcf4f6272f8`。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板。归一化启动时间、运行时间及策略版本 249 到 250 后，110 项的分析 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。Cam2DVI 整板包含 243 条 CDC 路径。
