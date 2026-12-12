# macOS 筛选后的时钟族总览 SVG

应用里的 Family Overview 启用名称查找或状态筛选后，主 SVG 按钮导出当前匹配的时钟族。图上标明筛选条件及匹配数量，保持总览表的行序和计数。没有匹配时也可导出筛选条件和空结果。下拉菜单提供完整工程总览，清除筛选后主按钮恢复导出完整工程总览。

后台导出在弹出保存对话框前记录可见时钟族和筛选条件。在对话框打开期间切换视图，文件仍使用这份快照。项目文件保护沿用原有导出流程。

## 本机验证

```sh
cmake --build "$build" --config Release --parallel 5
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error \
  -R '^gui\.(clock_topology|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
```

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，Release 构建启用编译警告即错误。两项定向测试通过，用时 1.07 秒。测试比对匹配行、计数、筛选条件，覆盖长名称查询与空结果、清除筛选、后台导出快照和完整工程菜单。使用快速查看核对有匹配和无匹配两种 SVG 的实际排版。完整工程总览 SVG 和时序清单 SVG 与基线逐字节一致。

全量串行 CTest 通过 1,098 项，用时 66.74 秒。本地 arm64 应用通过严格签名校验。原生启动验证只运行一次，窗口持续可见四秒后正常退出，结束时 OpenCDC 进程数为 0。
