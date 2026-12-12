# macOS 同步器输出端口搜索

在 macOS 15.3.1 arm64 上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.10.3 的 Release 构建验证。对照版本为 `b4e133d`。

## 复现与行为

`tests/cli/RunLoweredOutputDepth.cmake` 生成 `search.ocdc.json`。两条独立的两拍链分别提供第一拍旁路和正常第二拍输出。旧版搜索已经画出的 `TOP.TAPS[15]` 得到空表，新增桌面回归在 `output filter missed a drawn port` 处失败。

现在 **CDC Paths** 按字面量匹配源、目标、跨域信号和选中路径最早观测到的寄存器位所驱动的顶层输出。大小写和搜索词两端空白不影响匹配。原理图和 HTML 仍最多列出该位的八个输出位。更多端口按物理寄存器位共享，搜索时每组只扫描一次。路径详情给出首个匹配的图外端口、连接类型和声明链接。

验证中，`taps[1]` 与 `taps[0]` 先后显示反相及组合逻辑连接，`debug_probe` 的链接打开源文件第 2 行。`unrelated` 选中另一条链。常量屏蔽的 `masked`、越界的 `taps[16]` 和只从后级引出的 `stable` 均无结果。清除搜索后恢复两条路径。

## 验证命令

以下命令从已配置的 Release 构建目录运行。

```sh
cmake --build . --target opencdc opencdc_tests opencdc-gui --parallel 6
bin/opencdc_tests '[output-observation],[output-expression-audit]'
ctest -R '^gui\.output_observation$' --output-on-failure --no-tests=error
QT_QPA_PLATFORM=cocoa bin/OpenCDC.app/Contents/MacOS/OpenCDC --output-observation-test "$PWD/tests/lowered_output_depth" --screenshot "$PWD/search.png"
ctest --parallel 6 --output-on-failure --no-tests=error
```

专项单元测试通过 9 项、2,402 条断言。桌面测试覆盖 14 个 Verilog、VHDL、复位和位选择样例，以及新增的双路径搜索工程。15 个工程的普通和严格模式共 30 组对照，退出码、JSON 中的 CDC 数据和验收结果均与基线一致。新工程普通模式返回 0，严格模式返回 5。

完整 CTest 通过 1,215 项。使用 `cpack -G DragNDrop` 构建的 DMG 通过 `hdiutil verify`，只读挂载后应用通过 `codesign --verify --deep --strict`。使用包内应用再次运行上述桌面测试，在副本中为 `search.v` 增加 `output [32767:0] extra` 和 `assign extra={32768{m}}`，保留 `debug_probe` 在声明列表最前面。两轮都验证了省略端口的定位与源码跳转。

包内 CLI 在独立的 32,768 位单源扇出样例中仍只画八个输出位。使用 `/usr/bin/time -l` 单次测量时，旧版和候选版的峰值常驻内存分别为 19.8 MB 和 25.7 MB，严格模式均返回 5。此测量仅给出该输入的开销示例。

## 范围与限制

此功能按选中路径已有的最早观测点找输出，无法据此推断外部接口时序。额外输出索引的内存占用随实际匹配端口数增加。规则、豁免、严格验收策略 291 和机器报告结构均保持原样。本阶段仅验证 macOS arm64。
