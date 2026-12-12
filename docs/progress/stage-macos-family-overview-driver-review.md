# macOS 时钟族总览的驱动复核

**Family Overview** 为存在未确认黑盒驱动的项目显示 **Driver review**，每个时钟族统计受影响的时钟数。**Unconfirmed drivers** 筛选可与时钟名搜索叠加。计数列与时序待核验、CDC 发现、黑盒跳过路径各自独立。

激活计数或点击 **Review drivers** 时，直接定位唯一受影响的时钟，有多个时钟时可从菜单选取。跳转在完整时钟树中突出所选时钟。回到总览会保留筛选，重新分析后如已无未确认驱动，则回到全项目视图。

全项目及筛选后的 SVG 与桌面使用同一计数，时钟和 CDC 分析模型沿用已有结果。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3。Release 构建启用编译警告即错误。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 5
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test \
  --screenshot "$preview" "$project"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
```

- 纯时钟模型回归验证了两个受影响的时钟共用一个时钟族、其他族的零计数、时钟名搜索组合、多个时钟的菜单选择、返回后保留筛选及重跑后的清理。
- 用已有的共用 PCIe 时钟工程核对了总览，`top.usr` 显示一条驱动复核计数，时序待核验和 CDC 计数保持原值。按 Return 可从该计数直接定位到对应卡片。桌面表和导出项目总览均显示该计数。
- Quick Look 核对了导出的项目总览，驱动复核计数与列标题完整可见。本机 CTest 共 1,101 项全部通过，用时 68.74 秒。串行验证结束后无残留 OpenCDC 进程。
