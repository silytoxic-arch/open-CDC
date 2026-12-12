# macOS 物理对象查询失败传播

基线为本地提交 `8e3f4fb`。在端口、引脚、网络和单元上使用当前不支持的筛选属性时，旧版报告警告并返回空集合。把这一结果传给 `get_clocks -of_objects` 后，Tcl 的 `llength` 会触发空集合回退分支。在复现工程中，分支把 A 与 B 声明为物理互斥，A 到 B 分频域的一条跨域路径因此消失。

失败的查询保留原有诊断并返回待核验的 Tcl 值。调用者据此保留原有跨域证据，并暂缓导出受影响的生成时钟和异步分组。物理对象遍历遇到不支持的对象类型时也保留整体待核验状态，避免使用剩余结果创建路径例外。合法的筛选、遍历及空集合仍按其实际匹配结果求值。Strict CDC 策略更新为 251。

## 回读对照

| 输入 | 基线 | 修复后 |
|---|---|---|
| 端口、引脚、网络、单元的失败筛选 | 启用物理互斥回退分支，只报告一条跨域路径 | 条件待核验，回读保留两条未知跨域路径 |
| 引脚遍历同时接收单元与不支持的端口对象 | 仅使用单元的引脚建立一条假路径 | 操作数待核验，局部命中不形成假路径 |
| 合法的端口筛选且无匹配 | 正常使用空集合并执行回退分支 | 仍执行同一分支 |
| 仅使用有效单元的引脚遍历 | 建立指定的假路径 | 仍保留同一例外 |

回归覆盖无效选项、原生正则分支、`-of_objects` 上的筛选及 Quartus 对象查询。输入端口不唯一、合法查询无匹配等现有诊断继续由各自的解析路径处理。

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 196 个用例及 3,747 条断言。

完整 CTest 通过 1,066 项，用时 36.22 秒。

只读挂载 DMG 后，包内 CLI 的七组对照、建议 SDC 回读和 HTML 检查通过。Cocoa 后台导出、200 时钟 JSON 和 800 时钟矩阵通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `32a9de0068984eb83384f8960df67d291c63f3faaecec4d5cb09a80ba3d6b871`。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板。归一化启动时间、运行时间及策略版本 250 到 251 后，110 项的分析 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。Cam2DVI 整板包含 243 条 CDC 路径。
