# macOS 大型 CDC 路径表排序

基线为 `4af56ca`。原路径表在 Qt 每次比较行时将端点或信号名称从 UTF-8 转换为 QString。现在模型按行保存当前时钟、源端、目的端或跨越信号排序列已用到的名称。换列时释放旧名称，更换分析结果时清空整个缓存。Qt 继续处理名称比较和重排行，路径编号和位宽仍按数值排序。

`gui.review_filters` 比对 Qt 解码后的名称顺序，并验证过滤移除和恢复行时保持排序、同样行数的新结果使用新名称，以及排序后选中的路径 ID。合成用例含相等键、补充平面字符、BMP 私用区字符和无效 UTF-8，另测试路径编号和位宽的升降序。

## 大工程对照

使用 [规模基准](../benchmarks.md) 第 8 节生成的 `soc_100k` 和 `soc_1m`。在 Apple M4（`Mac16,10`、32 GiB、macOS 15.3.1）上以 Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3 构建 arm64 Release，启用警告即错误。两版使用同一自测代码，应用完成分析和视图加载后才开始排序计时。

原生 Cocoa 自测按同一顺序对 **Source**、**Destination**、**Crossing signal** 三列执行升序和降序。分别累计三次切换到新列和三次反转顺序所用的时间。每版每个设计运行三轮并交替先后顺序。

```sh
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC \
  --review-filter-test bench/soc_1m/bench.ocdc.json
```

| 工程 | 路径数 | 三次换列的中位数，基线 → 新版 | 三次反转的中位数，基线 → 新版 |
|---|---:|---:|---:|
| `soc_100k` | 17,788 | 142.05 → 50.85 ms | 193.18 → 54.62 ms |
| `soc_1m` | 177,745 | 1,204.89 → 417.04 ms | 1,437.40 → 390.10 ms |

各轮检查每条路径恰好出现一次，并按实际表格顺序逐项记录六次排序的路径 ID。每种规模下，两版的完整顺序 SHA-256 一致，包括名称相同的行。百万用例全程峰值 RSS 中位数为 2,969 MB 和 2,988 MB，覆盖分析、视图与排序，无法单独归因于缓存。耗时只计量同步排序操作，界面重绘和分析时间在计时范围之外。

## 本机回归与交付

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,005 项。DMG 校验和应用签名检查通过。CLI 与桌面应用均为 arm64、最低部署目标 macOS 15.0。只读挂载后，包内 Cocoa 应用通过 100k 工程的排序和筛选自测，六次排序的路径 ID 顺序与基线一致。包内严格模式通过正常与违规用例，桌面后台报表导出通过输入保护和关闭等待检查。Strict CDC 策略为 223。

DMG 的 SHA-256 为 `bd8417976878a7db21794db0e1337f03aa18b929e0eaec377b09365d1c9d105c`。
