# macOS 时钟树状态复核

基线为 `930f068`。时钟树可以区分显示违规和待复核，但从时钟打开的是两个类别合并后的列表。用时钟 A 同时具有一条违规和一条待复核路径的工程验证了菜单缺少单独的违规路径入口。

点击时钟树摘要中的非零计数，可在 CDC Paths 打开对应类别。在完整时钟树中，计数范围是当前时钟族。在 **Direct connections** 中，范围是当前选中的时钟。右键单张时钟卡片可打开该时钟对应类别的路径。待复核包括需要复核和潜在风险。路径列表的 **Back to filtered paths** 恢复进入复核前的筛选。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json --screenshot mixed.png
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app
```

磁盘空闲空间降至约 32 MiB 时，回归测试报告出现 `No space left on device`。对四组逐字节相同的本地历史测试报告复用 APFS 磁盘块。核对每个文件仍保留独立路径、原内容、修改时间、权限及扩展属性后，测试前可用空间回升至约 382 MiB。

回归验证时钟族摘要、单时钟摘要及右键菜单请求对应的路径，待复核保留潜在风险，并恢复此前的路径筛选和示意图选择。完整 CTest 复跑通过 1,093 项。封装版以原生 Cocoa 复测混合用例、合成时钟树和 Colorlight 工程。混合用例的局部 SVG 和合成方向报告与基线逐字节一致。应用通过 arm64 架构和签名校验，经 Launch Services 冷启动后，相隔四秒两次观察到同一主窗口。
