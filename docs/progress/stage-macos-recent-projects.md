# macOS 最近打开的工程

基线 `350169d` 的 File 菜单需要通过文件对话框重新定位工程。含显式网表选择的 Gowin 工程还需要重新选择 `.vo` 文件。

**File → Open Recent** 保存最近成功打开或保存的十个工程，同一个入口再次使用时移到首位。选中工程会重新读取工程文件并运行分析。历史记录及 Gowin 网表选择保存在本机偏好设置里，**Clear Recent Projects** 可清空记录。分析期间暂停使用该菜单。工程文件暂时不可用时，菜单保留原来的入口，打开失败会在 Messages 显示错误并保留当前工程。

## 回归验证

复用包含两个 `.vo` 替换件的 Gowin 导入测试工程。独立进程验证成功打开、保存为 OpenCDC 工程、重复打开后的排序、十项上限及含 `&` 的符号链接路径。下一次启动验证链接失效后保留当前工程，在菜单中重开 Gowin 工程时恢复两个网表并完成分析。清空历史后核对当前结果及下次启动时的空菜单。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。定向 CTest 6 项、Cocoa 跨进程自测及完整 CTest 950 项全部通过。应用版本为 0.96.1，Strict CDC 策略版本为 152。CLI 与通过 109 个真实工程配置对照的构建逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两者均通过 arm64 架构、应用 ad hoc 签名及 SHA-256 校验，并用包内 Cocoa 应用完成工程历史和窗口布局的跨进程回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa cmake "-DEXE=$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    "-DWORK=$PWD/recent-projects-candidate" "-DGOWIN=$PWD/build/tests/gowin netlist work/board.gprj" \
    -P ../worktree/tests/cli/RunRecentProjects.cmake
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/recent-projects-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/recent-projects-packages"
```
