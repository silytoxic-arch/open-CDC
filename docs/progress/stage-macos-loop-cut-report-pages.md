# macOS 组合环路报告分页

基线 `3384277` 的 Strict CDC 会统计全部组合环路切断记录，桌面报告只列出前 500 条。用带 503 个独立组合环路的工程复现。原生 Cocoa 回归能取得分析结果及 503 条切断记录，旧报告的首屏仍创建 500 行，并且没有后续页入口。

macOS 桌面报告每页最多显示 100 条组合环路切断记录。每条记录使用分析结果中的顺序和全局索引，依赖与被依赖端点都使用各自的源码位置。Strict CDC 的 `View loop cuts` 链接打开报告中的切断记录区。组合环路与时钟对分别记住当前页。更换分析结果时，两处都从第一页开始。

导出的 HTML 保留前 500 条预览，JSON 的 `cdc.combinationalLoopCuts` 继续保存完整记录。CLI 样本输出的 HTML 预览有 500 条，JSON 有 503 条。JSON 的最后一条分别指向第 1008 和 1009 行的赋值语句。

## 回归验证

`gui.loop_cut_pages` 运行包含 306 条有向时钟跨域和 503 条切断记录的实际工程。用例覆盖首屏、第二页、末页、越界和负数页码、末条记录的两个端点、两处分页互相保留，以及更换工程后的旧链接。既有回归继续检查时钟对跨域筛选、单条环路记录和导出。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

11 项定向 CTest、973 项完整 CTest 和原生 Cocoa 自测均通过。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。包内 Apple Silicon 应用均通过 ad hoc 签名和原生 Cocoa 分页回归。两个包均通过 SHA-256 校验。TGZ 第一次验证时临时空间不足，清理可重建的暂存后用同一份 TGZ 运行完整包内验证。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --loop-cut-pages-test
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/loop-cut-pages-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/loop-cut-pages-packages"
```
