# macOS 时钟树的选中时钟全名

基线 `112a535` 的时钟族画布依赖悬停提示显示卡片缩写对应的全名。新增回归断言复现了选择后缺少可复制全名的情况。

单击时钟卡片即可高亮时钟，并同步选择寄存器分组。画布下方的只读区域会随鼠标、键盘或搜索选择更新。长名称可换行和滚动，复制按钮直接复制分析模型里的完整名称。重名时钟仍可通过卡片和寄存器分组区分。拖动保留当前选择，单击直接连接的相邻时钟会打开其连接图。切换到 CDC Flows、选择因筛选消失或清空工程时，已选名称区域会收起。

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
export LC_ALL=en_US.UTF-8
preview="$PWD/macos-clock-tree-selection/preview"
mkdir -p "$preview"
cmake --build build --config Release --target opencdc-gui --parallel 3
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.(clock_(topology|pair_review|register_review|relation_sources)|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview/synthetic.png"
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview/cam2dvi.png" "$PWD/case-coverage-three/cam2dvi.ocdc.json"
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

合成预览显示了带特殊字符的完整层次名称。回归用例在离屏会话核对长名称和重名时钟的剪贴板内容，并验证再次点击已高亮时钟时恢复寄存器选择。Cam2DVI 的 620 像素宽窗口预览验证了直接连接图的横向适配和所选名称。八份整族、直接连接和 CDC 方向的 SVG 与离线 HTML 样本与基线逐字节一致。

最终版定向 CTest 串行通过 6 项，含 Strict CDC 夹具，耗时 25.20 秒。全量 CTest 串行通过 1,095 项，耗时 76.63 秒。签名包只启动了一个实例，主窗口连续可见四秒后正常退出。发布包通过 arm64 架构与严格签名校验。验证结束后无 OpenCDC 进程，临时 RAM 卷已卸载。
