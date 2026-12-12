# macOS 示意图 PNG 尺寸

基线 `88d88b8` 直接按两倍场景宽高分配 PNG 画布。原生 Cocoa 测试输出了 40,000 × 320 像素，测试的远端色块仍可见。Qt 说明栅格绘制超出约 32,768 的设备坐标时可能被裁切。[QPainter 渲染限制](https://doc.qt.io/qt-6/qpainter.html#limitations)

macOS 现在按比例绘制整个场景，限制单边为 32,760 像素、总面积为 3,200 万像素。边长限制让画布坐标留在 Qt 的受支持范围内，像素总数限制将 32 位画布控制在 128 MB 以内。尺寸和预算允许时采用两倍分辨率。无效尺寸或无法分配的位图会报错，写入前的失败保留已有文件。

## 回归验证

`gui.schematic_png_bounds` 从真实 smoke 工程打开示意图并检查常规 PNG 的两倍分辨率。宽图和大面积渲染用例在实际 Qt 场景上绘制两端的色块，读取 PNG 双端像素确认内容完整。用例还核对不合法的零宽场景导出失败时，目标文件逐字节保持原样。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

9 项定向 CTest、979 项完整 CTest 和原生 Cocoa 自测均通过。宽图输出 32,759 × 262，大面积图输出 6,014 × 5,320。CLI 二进制与上一阶段的本地 TGZ 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两份包内应用均通过 Apple Silicon 架构核对、ad hoc 签名验证和原生 Cocoa PNG 回归。两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --schematic-png-bounds-test ../worktree/examples/smoke/smoke.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/schematic-png-bounds-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/schematic-png-bounds-packages"
```
