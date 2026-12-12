# macOS 混合 Tcl 列表中的对象和文字

基线为本地提交 `3bcce98`。旧版在 `llength`、`lindex`、`foreach` 和部分对象集合命令中只使用已经解析为设计对象的成员。对由端口查询和普通文字组成的两个成员的列表，计数或遍历可能只看到一个成员。在复现工程中，这会错误触发物理互斥分组，使一条跨域路径消失。相同的成员丢失也会使假路径或时钟声明只使用集合的有效部分。

已知的混合列表保留物理对象身份、文字内容和顺序，供 Tcl 通用列表操作使用。只接受对象的查询及约束则检查完整集合。带有普通文字成员的对象集合进入待核验状态。`get_clocks -of_objects` 另行检查输入是否都是物理设计对象。既有纯文本选择器和纯对象集合继续沿用原来的解析规则。Strict CDC 策略更新为 252。

## 复现与回读

| 输入 | 基线 | 修复后 |
|---|---|---|
| `concat` 后按列表长度决定互斥分组 | 少计文字成员，错误应用分组，只报告一条跨域路径 | 返回正确计数，保留两条跨域路径 |
| `list` 后用 `foreach` 累计 | 漏掉文字成员，错误应用分组 | 按原顺序访问两个成员 |
| `list` 或 `lappend` 加入含空格的文字后索引 | 不能验证两个成员及其位置 | 从首项取得原端口对象，末项返回完整文字 |
| 混合列表作为时钟目标或引脚查询输入 | 部分重定义时钟，或从局部结果创建假路径 | 记录未解析集合，原约束和受影响跨域路径保留 |
| 混合列表作为 Quartus 集合计数输入，或用时钟对象作为物理查询输入 | 使用部分对象或跳过不适用对象 | 集合待核验，相关 Tcl 条件不应用 |

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 197 个用例及 3,835 条断言。

完整 CTest 通过 1,067 项，用时 36.22 秒。只读挂载 DMG 后，包内 CLI 的八组列表和约束对照、建议 SDC 回读和 HTML 检查通过。Cocoa 后台导出、200 时钟 JSON 和 800 时钟矩阵通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `198d7a773436b29a29b102e09edc46568677afe0e737676dc677581f46876918`。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板。归一化启动时间、运行时间及策略版本 251 到 252 后，110 项的分析 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。Cam2DVI 整板包含 243 条 CDC 路径。
