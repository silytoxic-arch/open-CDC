# macOS 时钟树家族列表按当前状态排序

基线 `806e443` 中，时钟树选中 **Review only** 后，家族下拉列表仍按违规数优先排序，并显示两种发现的总数。选择器与当前图形的状态不一致，可能先列出待复核数为零的家族。**Violations only** 也会继续显示待复核计数。

家族列表在筛选时把当前状态的计数放在名称左侧，并将匹配较多的家族排在前面。无匹配的家族保留为零项，仍可直接选取。切换筛选、进入 CDC Flows 或重新分析后，选择器按时钟家族标识保留同一家族。

## 本机验证

使用合成工程验证混合违规和待复核、无匹配家族、重跑后的排序和选中项、图形切换，以及选择家族后图上显示的时钟和路径是否一致。

在 macOS 15.3.1 arm64 上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.10.3 构建 Release。7 项定向 CTest 通过。离屏预览确认同一列表按 2、1、0、0 条待复核排列，计数及家族名称完整可见。

全量 CTest 串行通过 1,094 项，耗时 76.41 秒。签名应用在桌面冷启动后主窗口连续可见四秒，测试实例随后正常退出。发布包通过 arm64 架构与严格签名校验，检查结束时无 OpenCDC 进程。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 3
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot preview.png
cmake --build build --config Release --target opencdc-macos-app-checked
```
