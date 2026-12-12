# macOS 离线 CDC 矢量图尺寸

基线 `09d8966` 的离线报告总是把矢量图缩到浏览器可用宽度。Chrome 中 430 像素的窗口将 760 像素宽的 SVG 压到 333 像素，方向标签和计数随图缩小。

方向页和双向对比共用 **Actual size** 设置。打开后使用 SVG 的原尺寸，横向视野居中显示箭头和判定计数。滚动绘图区域可以核对发起与接收时钟，绘图获得键盘焦点后也可用左右方向键平移。切换时按原图位置保持纵向视野，页内导航在滚动时固定在图形上方。关闭 **Actual size** 可恢复整图适配。打印沿用页面适配样式，下载使用原 SVG 尺寸。

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
export LC_ALL=en_US.UTF-8
cmake --build build --config Release --target opencdc-gui --parallel 3
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.(clock_(topology|pair_review|relation_sources)|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview/synthetic.png"
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

Chrome 158.0.8127.89 以本地文件验证了 430 像素宽窗口中的整图适配与 760 像素原尺寸切换。定位到第 13 个方向后切换尺寸，选中行中心的位移小于 5 像素。方向计数居中可读，滚动区支持键盘平移，整个页面没有横向溢出。第二页、双向对比、恢复整图适配和打印样式通过验证。另实际下载了单向和双向 SVG，并核对箭头数量、作用范围和完整长时钟名。浏览器检查没有外部资源请求。

针对性 CTest 串行通过 5 项，含 Strict CDC 夹具，用时 25.19 秒。全量 CTest 串行通过 1097 项，用时 77.69 秒。arm64 本地应用的签名通过验证，唯一的原生测试实例主窗口连续可见四秒后正常退出。检查结束后无 OpenCDC 进程。
