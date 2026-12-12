# macOS 从时钟族总览核验时序

基线 `d833756` 的 Family Overview 显示每族的待核验时钟数量。双击该计数或使用工具栏的 Timing review，现可打开所选族的清单，逐行查看时钟名称、核验原因和直接来源。Locate clock、双击清单行及回车键均可打开完整族树，高亮所选时钟及其来源链。Back to families 返回此前选中的族，保留原来的树筛选。进入时钟树定位时显示全部时钟。

纯时钟分析可使用同一清单。重新分析后按时钟身份恢复所选族和时钟。该族的问题消失时仍可返回总览，族已不存在或并入其他族时回到总览。清单复用时钟树的核验状态和原因。总览 SVG 的计数与布局继续由原有导出流程生成。

## 本机验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，Release 配置，启用编译警告即错误。原构建目录写入编译依赖文件时遇到磁盘空间不足，改用临时内存卷容纳完整构建目录并复用已缓存的离线依赖。

```sh
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DOPENCDC_WARNINGS_AS_ERRORS=ON -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
  "${offline_dependency_options[@]}"
cmake --build "$build" --config Release --parallel 5
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error \
  -R '^gui\.(clock_(topology|pair_review|relation_sources)|background_clock_svg_export)$'
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview/synthetic.png"
QT_QPA_PLATFORM=offscreen "$gui" --clock-topology-test --screenshot "$preview/cam2dvi.png" "$cam2dvi"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
cmake "-DGUI_BUILD_DIR=$build/src/gui" "-DAPP_OUTPUT_DIR=$local_release" \
  -DAPP_CONFIG=Release -DAPP_COMPONENT=OpenCDC "-DAPP_STAGING_ROOT=$scratch" \
  "-DAPP_STARTUP_CHECK=$PWD/tools/macos/check-app-launch.sh" -P cmake/MacDevelopmentApp.cmake
```

定向 CTest 串行通过 5 项，用时 22.38 秒。测试覆盖纯时钟结果、CDC 与时序复核各自的入口、重新分析后保留时钟、时序问题清零、时钟族合并、键盘定位和 SVG 来源链。Cam2DVI 的 `clk` 族清单完整显示 `clk_74_25`、`Generator period unverified` 和直接来源 `clk`。合成样例展示自身发生时序问题的 `candidate` 和未能核验上游时序的 `candidate_div`，名称中的 `&` 在标题中正常显示。Cam2DVI、合成 CDC 和纯时钟三份总览 SVG 与基线逐字节一致。

全量 CTest 串行通过 1,098 项，用时 72.36 秒。签名后的 arm64 应用只启动一次，主窗口持续可见四秒后正常退出。发布到原本地应用路径后再次通过严格签名校验。临时内存卷已卸载，最终进程检查显示 0 个 OpenCDC 进程。
