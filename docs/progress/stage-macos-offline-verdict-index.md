# macOS 离线 CDC 方向索引状态筛选

基线 `39ef232` 的离线方向索引只支持时钟名查找。用户需要从每个方向的计数判断状态。新增回归用例覆盖只导出一种状态的报告，以及跨两页包含违规、待复核和混合方向的报告。

索引按实际导出的状态标记每个方向。当报告包含两种状态时，可筛出有违规或有待复核结果的方向，也可叠加时钟名搜索。混合方向符合两种筛选。筛选会显示匹配方向数，无匹配时给出提示。

方向链接继续定位到原报告页的 SVG 箭头。打开双向对比时会显示原报告中的两个方向，下载的 SVG 保留原报告的状态范围与所选方向的计数。筛选控件在窄屏上自动换行。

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

Chrome 使用本地文件验证了 19 个方向的全部视图、17 个有违规的方向和 3 个有待复核的方向。组合名称筛选后可得到 1 条结果，无结果和清空筛选也通过浏览器交互检查。从筛选结果定位到第二页的高亮箭头，跨页双向对比正确显示两个方向。下载的混合 SVG 带有两类计数和一个箭头。430 像素宽的预览包含可操作的筛选控件，页面无横向溢出。单一状态报告的名称搜索通过，浏览器检查没有外部资源请求。

针对性 CTest 串行通过 5 项，含 Strict CDC 夹具，用时 25.46 秒。全量 CTest 串行通过 1097 项，用时 77.71 秒。签名的 arm64 本地应用通过启动检查，唯一的测试实例主窗口连续可见四秒后正常退出。验证结束后无 OpenCDC 进程。
