# macOS 联合时序例外筛选

基线 `00606a2` 在 `combined_exception_split` 工程中正确识别了四位总线的联合覆盖，但 Cocoa 的已覆盖筛选显示零条路径和零条规则命中。界面只检查是否存在可用于匹配豁免的共享例外文本。

分析结果显式记录多个例外共同覆盖全部已分析依赖的状态。macOS 的 **Confirmed exception coverage** 包含这种路径，并标为 **Combined coverage**。**No confirmed exception coverage** 显示完整覆盖未获确认的路径。**Unresolved endpoint exception** 可查看端点范围仍待核验的路径。按时序例外创建豁免仍要求路径有可匹配的具体例外条款。

## 回归验证

Cocoa 和 offscreen 自测分别检查按位联合覆盖、缺少 hold 条款、同一异步复位组内的两个独立例外、两条明确的 setup/hold 条款，以及同一总线内的已确认和待确认端点。逐项核对路径及规则命中的筛选结果，并核对联合覆盖的展示和豁免按钮状态。

CLI 的两成员复位回归确认联合覆盖按原有语义保留风险判定。应用版本为 0.96.1，Strict CDC 策略版本为 152。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。

8 项定向 CTest、五组工程的 Cocoa 自测和 958 项完整 CTest 均通过。

对照 109 个固定的 SystemVerilog 和 VHDL 工程配置。退出码、诊断、展开、RTL、时钟分析、CDC 数据、严格验收及建议 SDC 均一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过架构、应用 ad hoc 签名和 SHA-256 校验，包内 Cocoa 应用通过五组联合覆盖回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    --exception-coverage-test "$PWD/build/tests/strict_cdc_check"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/combined-timing-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/combined-timing-packages"
```
