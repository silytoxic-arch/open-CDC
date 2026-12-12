# macOS CDC 路径跳转保留发现状态

基线 `b66e10a` 的混合关系回归中，**All findings** 已含一条待复核和一条违规。从待复核路径点击 **Show in CDC Flows** 后，打开的方向图仍同时显示两类发现。另一个回归从筛选后的时钟树通过时钟关系打开方向图，复现了家族列表仍显示时钟树计数的问题。

路径链接现在按该方向的违规和待复核数量分别核对当前可见范围。当前图恰好覆盖请求范围时，直接高亮对应箭头。需要缩小范围时，临时图和导出的单方向 SVG 都显示所选状态。双击箭头核对同一组路径，返回恢复原方向列表与筛选。通过关系矩阵打开方向图时同步更新家族列表，保留所选时钟家族。

## 本机验证

使用合成工程和 `endpoint_evidence_split_mixed.ocdc.json` 分别覆盖家族标签切换及混合发现方向。核对详情链接、方向图范围、SVG 标题和徽标、双击打开的路径以及返回后的筛选。

在 macOS 15.3.1 arm64 上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.10.3 构建 Release。6 项定向 CTest 通过。Quick Look 的 SVG 预览显示 A → b、1 条待复核及 **Review only**，标题为 **Selected CDC direction**。

全量 CTest 串行通过 1,094 项，耗时 76.29 秒。签名应用冷启动后主窗口连续可见四秒，测试实例随后正常退出。发布包通过 arm64 架构和严格签名校验，检查结束时无 OpenCDC 进程。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 3
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
cmake --build build --config Release --target opencdc-macos-app-checked
```
