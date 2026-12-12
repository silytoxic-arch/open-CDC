# macOS 时钟树的键盘复核

基线 `ba1c429` 已支持 CDC Flows 的键盘导航。Clock Tree 的方向键由画布用于滚动，按键无法高亮卡片或打开该时钟的路径。合成工程自测复现了这个缺口。

时钟树画布获得焦点后，左键回到直接源时钟，右键进入第一个可见的派生时钟，上下键移动到同列相邻的卡片。首次移动会选中根时钟。移动时保留当前家族筛选和缩放，并将卡片滚动到可见位置。Return 打开所选时钟在当前范围内的 CDC 路径，重复按住 Return 时保持同一次跳转。

在直接连接局部图中，左右键继续沿源和派生关系浏览，返回家族后仍使用原筛选。画布的辅助说明随当前图形一起更新。

## 本机验证

合成用例覆盖同列导航、源与派生关系、缩放保留、修饰键、被筛选隐藏的派生分支、Return 的状态范围、按键重复以及局部图返回。

在 macOS 15.3.1 arm64 上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.10.3 构建 Release。7 项定向 CTest 通过。

全量 CTest 串行通过 1,094 项，耗时 75.85 秒。签名应用冷启动后主窗口连续可见四秒，测试实例正常退出。发布包通过 arm64 架构和严格签名校验，检查结束时无 OpenCDC 进程。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 3
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app-checked
```
