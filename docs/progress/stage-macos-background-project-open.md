# macOS 后台打开工程

基线 `45052be` 已在后台重读当前工程。Cocoa 拖放回归占用线程池后确认，首次拖放新工程仍会在窗口回调返回前读取并启用清单。

现在 **Open Project**、**Open Recent**、Gowin 网表导入、拖放及启动参数共用后台加载。加载期间保留当前工程供浏览，各项导出和豁免写入仍暂停。成功读取后才切换工程、写入最近工程列表并开始分析。打开失败会显示原错误并保留当前工程及报告。在切换前取消，同样保留当前工程。若加载器已开始读取，取消会等待该调用返回。

支持的本地拖放请求以复制方式接收。清单内容无效时，后台加载结束后在 Messages 显示诊断。多文件、远程地址、目录及只允许移动的请求仍在拖放时拒绝。

## 回归验证

`gui.project_drop` 在后台读取排队时更新临时符号链接所指的清单，核对最终结果采用更新后的配置。用例覆盖同时拖入第二个工程、清单损坏、取消打开后仍可导出原报告，以及成功打开 Vivado 工程。`gui.recent_projects` 验证缺失项目保留原工程和列表顺序，成功打开 Gowin 工程会恢复选定网表并更新列表。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

14 项定向 CTest、965 项完整 CTest 和原生 Cocoa 拖放自测均通过。CLI 二进制与前一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个 Apple Silicon 包均通过应用 ad hoc 签名和 SHA-256 校验。包内 Cocoa 应用通过拖放、取消打开和最近工程回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    --project-drop-test "$PWD/../worktree/examples/smoke/smoke.ocdc.json" \
    "$PWD/../worktree/examples/vivado_project/demo.xpr"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/background-open-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/background-open-packages"
```
