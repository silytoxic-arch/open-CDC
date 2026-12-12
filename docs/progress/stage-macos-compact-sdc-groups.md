# macOS 多时钟 SDC 建议

以 `28f051b` 为基线。原生成器同时存储时钟族关系映射、可建议配对的集合，以及仅用于统计数量的逐对名称。新版按根时钟索引排列时钟族，将各族的配对存入上三角表。覆盖一对时就清除它的待处理计数。遇到阻止生成时钟组的工程级条件时只统计未知方向。CLI 输出、HTML 和桌面复用同一生成器。

分组仍按原先顺序选取最早的可建议配对，再逐个核对候选时钟族与组内每一族的关系。定向回归覆盖根时钟和派生时钟的索引交错、不完整的双向关系、冲突的时钟分组及每对只计一次。既有用例继续覆盖别名、路径最大延迟及未建模约束。200 个固定种子的小规模关系模型生成的建议文件和计数与基线逐字节一致。

## 本机性能与回读

Apple M4（`Mac16,10`、32 GiB、macOS 15.3.1），Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3 和 arm64 Release。两版各执行三次并交替顺序，下表为中位数。单独计量用例在时钟模型构造后直接调用 `suggestConstraints`，内存为该调用增加的进程峰值 RSS。端到端工程用 `/usr/bin/time -l` 计量分析、建议生成和退出，内存为全进程峰值 RSS。

| 用例 | 时钟对 | 基线耗时 / 峰值 RSS | 新版耗时 / 峰值 RSS |
|---|---:|---:|---:|
| 200 时钟工程，分析和导出 | 19,900 | 0.02 s / 37.55 MB | 0.02 s / 37.31 MB |
| 800 时钟工程，分析和导出 | 319,600 | 0.37 s / 400.02 MB | 0.25 s / 358.07 MB |
| 800 时钟模型，单独计量 | 319,600 | 126.90 ms / 72.52 MB 额外 | 3.03 ms / 5.51 MB 额外 |
| 1,600 时钟模型，单独计量 | 1,279,200 | 532.92 ms / 292.55 MB 额外 | 10.10 ms / 21.41 MB 额外 |

四组建议文件均与基线逐字节一致。端到端输入沿用 [200 和 800 时钟工程](stage-macos-clock-json-relations.md)。800 时钟工程回读建议后仍解析到 800 个时钟和 800 个寄存器，319,600 对关系均为双向异步。Strict CDC 继续报告原先未分析的异步输入。

固定提交 `810be643c83a47c26c7f06de2c3be652c9f44f73` 的 Loongson Chiplab（Artix-7 `xc7a200tfbg676-2`，顶层 `soc_top`）采用原始 XDC。两版分析均报告 6 个时钟、1,293 个已解析寄存器、138 条跨域、0 错误和 8 条告警，建议文件逐字节一致。回读只将 `mrxclk_0` 与 `mtxclk_0` 的两个未知方向变为异步。其余时钟关系保持一致。

```sh
/usr/bin/time -l opencdc analyze clocks-800/project.ocdc.json --quiet --require-clean --suggest-sdc suggested.sdc
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,009 项。镜像、应用签名和 SHA-256 校验通过。包内 CLI 和桌面主程序均为 arm64，最低部署目标为 macOS 15.0。只读挂载后，CLI 生成的 800 时钟建议文件与基线逐字节一致。Cocoa 应用通过同一工程的建议 SDC 后台导出，并通过输入保护、关闭等待和其他报表导出检查。包内严格模式的正常及违规用例均通过，策略版本为 223。

DMG 的 SHA-256 为 `1197936c3d7b47c4b87d3ac90a9a8070c4e54780658e176eaf9ec67b36126218`。
