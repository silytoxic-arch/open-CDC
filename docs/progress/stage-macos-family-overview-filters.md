# macOS 时钟族总览筛选

Family Overview 增加按时钟族名称查找和按状态筛选。名称匹配忽略大小写，两项条件同时生效。状态可选时序待核验、CDC 违规或 CDC 待复核路径。筛选显示匹配数，结果为空时禁用选中时钟族的操作。在搜索框按回车可以打开当前匹配族。

打开时序清单后返回总览会恢复筛选。重新分析时保留仍可用的条件和选中族。只有时钟分析结果时禁用 CDC 筛选，清空工程时清空筛选。项目总览 SVG 仍包含所有时钟族。

## 本机验证

```sh
cmake --build "$build" --config Release --parallel 5
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error \
  -R '^gui\.(clock_topology|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
```

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，Release 构建启用编译警告即错误。两项定向测试通过，用时 1.05 秒。测试覆盖名称和状态的交集、空结果、返回清单、回车打开、重新分析及 CDC 结果移除。合成样例的项目总览和时序清单 SVG 均与基线逐字节一致。应用实际渲染核对了名称输入框、状态下拉菜单、匹配数及表格行。

全量串行 CTest 通过 1,098 项，用时 70.77 秒。本地 arm64 应用通过严格签名校验。原生启动验证运行一次，窗口持续可见四秒后正常退出，结束时 OpenCDC 进程数为 0。
