# macOS 时钟族待核验清单 SVG

基线 `43e4a50` 的待核验清单显示单个时钟族，工具栏的 SVG 按钮此前导出整个工程的时钟族总览。现在主按钮导出当前时钟族的清单，下拉菜单可导出项目总览。清单与 SVG 使用同一组时钟、原因和直接来源。没有直接来源的行显示破折号，重新分析后清空的列表可导出核验结果已清零的说明。

SVG 保留完整名称，长名称在各自的列中换行。文件选择器与后台写入沿用现有快照和项目输入保护。选择目标期间切换页面，导出仍以点击时的清单为准。

## 本机验证

```sh
cmake --build "$build" --config Release --parallel 5
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error \
  -R '^gui\.(clock_topology|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
```

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，Release 构建启用编译警告即错误。两项定向测试全部通过，用时 1.10 秒。后台导出用例从清单按钮打开保存对话框，切换页面后比对快照，并检查从清单菜单导出项目总览。另有测试覆盖完整名称、直接来源、核验原因、重新分析后清空及输入文件保护。使用 macOS 快速查看检查了普通清单、长名称和空清单的实际排版。

全量串行 CTest 通过 1,098 项，用时 67.99 秒。通过 `cmake --build "$build" --config Release --target opencdc-macos-app-checked` 构建本地 arm64 应用，严格签名校验通过。唯一一次原生启动验证中，主窗口持续可见四秒，应用正常退出，验证后没有 OpenCDC 进程。
