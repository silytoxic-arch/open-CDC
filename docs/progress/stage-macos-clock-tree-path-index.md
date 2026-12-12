# macOS 时钟树的 CDC 路径索引

基线 `005c136` 在生成时钟树时计算路径数，从时钟或时钟族入口打开路径时再次遍历工程结果。新版按时钟、时钟族和状态存储连续索引范围。打开违规和待复核的混合范围时，按分析顺序合并两个范围。新分析发布后重建索引。

同一时钟或时钟族在一条路径中只计一次。路径身份沿用分析结果的 ID，状态筛选、豁免路径和无时钟发起端的处理沿用原有规则。回归用例为分析路径安排非连续 ID，核对混合列表、单状态顺序、同一时钟内部的路径以及重跑后的新路径身份。

## 性能测量

在同一台 Mac 的 Release 构建上，使用 200,000 条合成路径重复测量三次。每次测量分别取稀疏时钟和家族各 50 次点击、完整家族 10 次点击的中位数，再取三次结果的中位数。稀疏范围各包含两条路径，完整家族包含全部路径。数据包括按钮调用和路径查询，路径面板与原理图渲染单独由界面用例验证。

| 操作 | 基线 | 索引版 |
| --- | ---: | ---: |
| 准备时钟树 | 9.224 ms | 13.998 ms |
| 所选时钟的两条路径 | 5.297 ms | <0.001 ms |
| 所选时钟族的两条路径 | 4.546 ms | <0.001 ms |
| 完整时钟族的 200,000 条路径 | 4.598 ms | 0.701 ms |

性能夹具和原始日志保存在本地构建目录的 `macos-clock-tree-path-index`。夹具的索引行号数组包含 600,002 个条目，约占 4.58 MiB。索引增加了一次结果准备工作，后续查询只读取所选范围。

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
export LC_ALL=en_US.UTF-8
cmake --build build --config Release --target opencdc-gui --parallel 3
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.(clock_(topology|pair_review|relation_sources)|background_clock_svg_export)$'
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

合成工程和 Cam2DVI 的八份时钟族、直接连接和离线报告样本与此前存档逐字节一致。桌面混合判定用例验证了路径筛选、原理图同步和重跑后的复核范围恢复。

定向 CTest 串行通过 5 项，含 Strict CDC 夹具，耗时 25.52 秒。全量 CTest 串行通过 1,095 项，耗时 76.65 秒。签名应用启动检查只打开一个实例，主窗口连续可见四秒后正常退出。发布包的可执行文件摘要已更新，并通过 arm64 架构和严格签名校验。验证结束后无 OpenCDC 进程，临时 RAM 卷已卸载。
