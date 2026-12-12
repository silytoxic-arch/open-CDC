# macOS 时钟寄存器审查

基线 `fb9abd4` 在发布分析结果时，为每个时钟和常量时钟组生成前 500 个寄存器的界面行。组内第 501 个及之后的寄存器只计入剩余总数，无法从 Clock Domains 查看或跳转源码。

展开时钟或常量时钟组时加载首批寄存器。每批最多 500 条，激活末尾的加载行会追加下一批，并将选择移到首个新增条目。派生时钟仍显示在主时钟下面。自动展开的主时钟保留 `Show registers` 加载行。每条寄存器仍显示原来的时钟边沿、门控和时钟选择信息，或常量时钟原因。未解析时钟组继续通过既有的独立按钮逐批加载。

## 回归验证

`gui.clock_register_review` 用包含派生时钟和常量时钟的合成结果覆盖加载边界。它验证首次发布时只创建时钟及加载行，手动展开后生成首批，按 Return 可查看第 501 条及之后的条目。用例核对组内顺序、层次、边沿、门控和时钟选择、常量时钟原因、最后一条的源码位置，以及清空和重载结果。既有 Strict CDC 回归继续覆盖未解析时钟从报告到源码的跳转。

## 原生 Cocoa 测量

在同一台 Apple Silicon Mac 上各运行三次，使用 64 个时钟和 1 个常量时钟组，每组 502 个寄存器，共 32,630 条。计时只覆盖 Clock Domains 初始化已生成的分析结果。基线的中位时间为 146.046 ms，按需加载后的中位时间为 4.531 ms，下降约 97%。基线三次均在首次发布已构建寄存器行的断言上失败。新版三次均完成翻页、源码位置和重载验证。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

10 项定向 CTest、972 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过应用 ad hoc 签名、SHA-256 校验和包内原生 Cocoa 寄存器审查回归。本阶段在 Apple Silicon 上构建和验证。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-register-review-test 64
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/clock-register-review-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/clock-register-review-packages"
```
