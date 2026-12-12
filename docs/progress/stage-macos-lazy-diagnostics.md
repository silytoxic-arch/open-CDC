# macOS Messages 按需加载

基线 `b9a7f1d` 的 800 时钟工程产生 319,601 条诊断。Messages 会在结果发布时立即格式化并创建每条诊断的四个 Qt 表格项。Strict CDC 筛选会逐行修改表格的隐藏状态。

Messages 现直接引用分析结果中的诊断，只在视图请求时格式化严重级别、代码、正文、附注和位置。Strict CDC 筛选保留原始诊断顺序和源码映射。清除筛选会恢复全部诊断并保留当前选择。桌面操作产生的错误仍可追加。切换工程会清空旧行和选中状态。

## 本地测量

使用同一份合成 Verilog 工程，包含 800 个单寄存器实例和 800 条独立时钟约束。旧版和新版各在原生 Cocoa 运行三次，均显示 319,601 条诊断。就绪时间覆盖分析及结果界面初始化，进程峰值内存来自 `/usr/bin/time -l`，按十进制 MB 计算。表中为中位数。

| 指标 | 基线 | 按需加载 | 降幅 |
|---|---:|---:|---:|
| 分析及界面就绪 | 983 ms | 289 ms | 70.6% |
| 进程峰值内存 | 833.2 MB | 452.6 MB | 45.7% |

## 回归验证

`gui.message_model` 核对附注、源码位置、筛选后的原始顺序、操作错误追加和切换结果后的索引失效。Strict CDC 桌面回归核对报告链接显示正确诊断、跳转到原始源码、清除筛选后恢复全部消息及选择状态。工程打开和保存错误的用例继续核对追加到 Messages 的诊断。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

107 项定向 CTest、967 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与前一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过应用 ad hoc 签名和 SHA-256 校验，包内 Cocoa 应用通过 Messages 模型及 Strict CDC 诊断过滤回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" --message-model-test
QT_QPA_PLATFORM=cocoa /usr/bin/time -l "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    --smoke-test "$PWD/clock-matrix-large-hdl/project.ocdc.json"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/message-model-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/message-model-packages"
```
