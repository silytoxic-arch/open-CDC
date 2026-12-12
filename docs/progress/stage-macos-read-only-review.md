# macOS 重跑期间的只读审查

在基线 `887e260` 上，Cocoa 自测复现了一个界面状态问题。重跑时主菜单已停用报告导出，但保存入口仍能写出上一轮的 HTML 报告。示意图和豁免按钮也可能随选择变化重新可用。

同一工程重跑时，路径、规则、时序输出、豁免和示意图仍可浏览。分析线程运行期间，HTML、CSV、建议 SDC、PNG 和 SVG 的导出入口会拒绝写入，豁免新增、修改和删除会暂停。发出取消请求后继续保持只读，直到分析线程退出。此时可按当前结果和选择恢复操作。首次运行前的规则说明会保留到分析发布结果。

## 回归验证

`gui.read_only_review` 使用 `compound_waiver_setup` 和 `timed_output_mixed` 两个工程。自测核对首次分析的空状态、重跑时的结果保留、筛选和选择变化后的写入限制，以及取消结束后恢复的报告导出和豁免操作。所有测试写入均发生在临时目录。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

10 项定向 CTest、完整 962 项 CTest 和原生 Cocoa 自测均通过。CLI 二进制与前一阶段的本地归档逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过应用 ad hoc 签名和 SHA-256 校验，包内 Cocoa 应用均通过只读审查、取消状态和报告来源回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    --read-only-review-test "$PWD/build/tests/strict_cdc_check"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/read-only-review-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/read-only-review-packages"
```
