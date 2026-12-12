# macOS 未建模 RTL 报告分页

基线 `dd62cc9` 在首次发布桌面报告时生成每条未建模或近似处理的 RTL 记录。原生 Cocoa 夹具通过 3,003 个层次引用生成 3,003 条真实分析记录，并复现首屏一次性加载全部记录的行为。

macOS 桌面报告每页最多显示 100 条。各页沿用分析结果的顺序、完整计数和源码位置。Strict CDC 的详情链接仍定位到该章节。重新分析时从第一页开始。环路切断和时钟对继续使用各自的页码。导出的 HTML 和 JSON 包含完整的未建模 RTL 记录。

## 回归验证

`gui.unsupported_rtl_pages` 生成 203 条记录，逐页检查行数、顺序和全局源码链接。测试还核对负数和越界页码、末条记录的源码位置、完整 HTML 导出、重跑重置页码及工程切换后失效的旧链接。既有回归验证单条记录的 Strict CDC 跳转，以及环路和时钟对分页。

## 原生 Cocoa 测量

同一台 Apple Silicon Mac 对 3,003 条记录的夹具各测三次。计时从开始分析到桌面结果发布，包含分析和界面更新。基线为 175、184、174 毫秒，分页后为 116、117、113 毫秒。中位数从 175 毫秒降至 116 毫秒，下降约 34%。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

9 项定向 CTest、974 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两份包内应用均通过 Apple Silicon 架构核对、ad hoc 签名验证和原生 Cocoa 分页回归。两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --unsupported-rtl-pages-test 3003
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/unsupported-rtl-pages-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/unsupported-rtl-pages-packages"
```
