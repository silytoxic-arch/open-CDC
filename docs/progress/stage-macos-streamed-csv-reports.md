# macOS 大型 CSV 报告导出

以 `b4e4329` 为基线。旧版在写入事务暂存文件前生成整份 CSV 字符串，大型路径表会为拼接缓冲及其副本占用额外内存。新版的四种 CSV 共用一个格式化入口，每累计 64 KiB 左右的完整记录就把缓冲写入暂存文件。已有的成组发布、回滚和恢复检查仍用于 CLI 与桌面导出。字段转义、UTF-8 BOM、CRLF、列顺序及 Strict CDC 策略 223 沿用现有格式。

## 单独计量 CSV 发布

在同一台 Apple M4 Mac 上对 177,745 条已构建的合成路径执行 CSV 发布，交替运行两版各三次。以开始导出前和导出完成后的进程峰值 RSS 之差衡量导出阶段增加的内存。

| 实现 | 导出增加的峰值 RSS 中位数 | CSV 发布耗时中位数 |
|---|---:|---:|
| `b4e4329` | 310.08 MB | 0.194 s |
| 分块写入 | 0.98 MB | 0.099 s |

两版的四个 CSV 文件逐字节一致。该实验只计量报表阶段。整次分析的峰值还取决于模型和分析图占用，见 [macOS 规模基准](../benchmarks.md)。

## 端到端复测

| 设计 | 寄存器 | CDC 路径 | 分析和 CSV 的耗时中位数 | 分析和全部报表的耗时 |
|---|---:|---:|---:|---:|
| `soc_100k` | 102,378 | 17,788 | 0.79 s | 2.50 s |
| `soc_1m` | 1,023,456 | 177,745 | 24.78 s | 33.08 s |

每个用例的四个 CSV 均与基线逐字节一致。排除运行时间字段后，完整 JSON 内容一致。HTML 的 Strict CDC 摘要和 5,000 条待关注路径经检查。两组均有故意植入的违规，严格分析退出 3，分析错误和告警均为 0。百万用例的进程峰值 RSS 约为 2.9 GB。生成命令、CLI 参数和完整对照见 [macOS 规模基准](../benchmarks.md) 第 8 节。

## macOS 构建与安装包

在 macOS 15.3.1 上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 arm64 Release。配置启用 `OPENCDC_BUILD_GUI`。下列为本次构建、全量测试和打包的主要命令，测试和打包在 RAM 卷上的暂存目录运行。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

全量 CTest 通过 1,004 项测试。DMG 通过镜像校验，应用通过 `codesign --verify --deep --strict`。镜像内的 CLI 和 GUI 均为 arm64，主程序的最低部署目标为 macOS 15.0。镜像内的严格模式用例分别验证正常通过和违规拦截，CLI 导出的 100k 工程四个 CSV 与基线逐字节一致，桌面后台导出验证了输入文件保护和关闭等待。

通过只读挂载的 DMG 启动原生 Cocoa 界面，使用 `/usr/bin/time -l OpenCDC --smoke-test <project>` 各运行一次。桌面烟雾测试核对了层次、路径和源码跳转。

| 设计 | 分析和视图就绪时间 | 进程墙钟时间 | 峰值 RSS |
|---|---:|---:|---:|
| `soc_100k` | 0.875 s | 1.64 s | 462.54 MB |
| `soc_1m` | 24.554 s | 30.63 s | 2,979.66 MB |

该阶段的构建与验证范围为本机 macOS arm64。DMG 的 SHA-256 为 `c07e36fe48bc66844ae9f6610cf7077593db04b4525e2a6018c6efa4329f99e1`。
