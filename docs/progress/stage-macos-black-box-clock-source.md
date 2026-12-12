# macOS 黑盒输出时钟的来源

当某个推断时钟或 SDC 指定的时钟直接来自未知模块，**Clock Domains** 的 **Source** 列会显示驱动实例。单一来源可双击该列跳到实例化语句，双击时钟名仍打开时钟原有的定义位置。时钟树与 SVG 的悬浮信息显示实例、模块和信号，HTML 与 JSON 报告同时记录实例位置。

一个时钟声明可含多个实际黑盒输出。别名指向同一物理位时只记录一次。证据在直接驱动上采集，时钟种类、周期、关系和下游寄存器归属使用原有判定。厂商内置模型的合成时钟端点仍使用厂商模型自己的证据。

## 本机验证

```sh
cmake --build "$build" --config Release --parallel 5
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error \
  -R '^unit\.(Clock reports identify direct black-box|Arora V PLL variable)|^gui\.output_coverage$'
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
"$build/bin/opencdc" analyze "$project" --quiet --require-clean --json "$json" --html "$html"
```

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3。定向用例覆盖无约束黑盒时钟、多目标 SDC 声明、物理信号别名、内置厂商端点、界面源码跳转和 SVG。

最终构建复用 CLI 验收夹具跑完 3 项定向测试，用时 1.31 秒。全量串行 CTest 通过 1,100 项，用时 66.25 秒。

另用一个 SDC 声明同时选择 2,048 位黑盒输出总线和整条别名总线。报告记录 2,048 个唯一物理位，周期和下游寄存器保持原来的归属。

用 23 个本地 MultiBoot 源文件对比提交 `195109c` 的 CLI。原工程的时钟、CDC 和严格验收结果一致。用临时顶层将 MultiBoot 接到未知振荡器输出，两版都将 247 个寄存器归入该时钟。推断场景仍无周期，使用 SDC 声明的场景保留 12 ns。两种场景仅新增来源证据，严格验收均返回 5。

本地 arm64 应用通过严格签名校验。原生启动验证运行一次，窗口持续可见四秒后正常退出，结束时 OpenCDC 进程数为 0。
