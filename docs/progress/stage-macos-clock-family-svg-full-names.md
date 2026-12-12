# macOS 时钟族 SVG 的完整分支名称

基线 `8df7d15` 的整族 SVG 在标题显示根时钟全名。部分派生时钟的全名只写入悬停提示，Quick Look 等静态预览只显示卡片缩写。时钟树回归用例复现了全名缺失。

整族 SVG 现在把当前可见分支的缩写和全名放在图下方，并在图例区显示位置提示。长名称按列宽换行，宽图使用两列，窄图使用一列。全名保留为 SVG 文字，根时钟全名随标题显示一次。

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
export LC_ALL=en_US.UTF-8
preview="$PWD/macos-tree-family-full-names/preview"
mkdir -p "$preview"
cmake --build build --config Release --target opencdc-gui --parallel 3
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.(clock_(topology|pair_review|pair_pages)|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview/synthetic.png"
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot "$preview/cam2dvi.png" "$PWD/case-coverage-three/cam2dvi.ocdc.json"
qlmanage -t -s 1150 -o "$preview" "$preview/synthetic-tree-full-family.svg" "$preview/synthetic-tree-full-filtered.svg" "$preview/cam2dvi.svg"
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

Quick Look 的三张预览覆盖两列全名、筛选后的单列全名和 Cam2DVI 实际工程。Cam2DVI 的四条 DDR 数据通道均可通过缩写对应到完整名称。预览中的名称、状态标记和箭头完整显示。直接连接、CDC 方向图和离线 HTML 的九份现有样本与此前存档逐字节一致。

定向 CTest 通过 5 项，含 Strict CDC 夹具，耗时 25.85 秒。全量 CTest 串行通过 1,095 项，耗时 76.10 秒。签名包的启动检查只打开一个实例，主窗口连续可见四秒后正常退出。发布的新包通过严格签名和 arm64 校验。验证结束后无 OpenCDC 进程，临时 RAM 卷已卸载。
