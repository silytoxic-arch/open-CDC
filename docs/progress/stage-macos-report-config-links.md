# macOS 报告导出的配置链接保护

基线 `89ae6d8` 只记录间接配置当时解析到的目标。嵌套 `.f` 文件清单或 Gowin 综合设置的符号链接改指之后，保留的分析结果仍可导出，但 HTML 导出能经该链接写入新目标。两项桌面回归分别在临时工程中复现了这一覆盖。

macOS 读入配置时保留入口路径及当时的实际目标。既有导出检查同时核对这些路径。配置入口在导出时解析到新目标，已读目标也继续受到保护。嵌套清单的 HDL 路径解析、循环检测和源文件去重沿用原规则，项目保存及报告格式沿用现有版本。

回归测试覆盖重跑前的链接、直接新目标和直接旧目标，同时检查示意图 SVG 导出、等价重跑取消、真实重跑和另存后的配置保护。

## 本机验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.10.3 构建 Release，启用警告即错误。6 项定向回归通过。全量 CTest 串行通过 1,094 项，耗时 75.82 秒。

打包目标只启动一个签名后的桌面测试实例。主窗口连续可见四秒后正常退出。发布的本地应用通过 arm64 与严格签名校验，检查结束时无 OpenCDC 进程。

比较了基线与修复后 CLI 的退出码和 JSON，比较时排除了时间戳和运行计时。时钟、路径、诊断和 Strict CDC 判定均与基线一致。

| 工程 | 固定提交 | 退出码 | CDC 路径 |
| --- | --- | ---: | ---: |
| taxi KC705 RGMII | `cc70b270b910d369ab1ad7b3855e76399fd461f1` | 5 | 76 |
| taxi ADM-PCIE-9V3 | `cc70b270b910d369ab1ad7b3855e76399fd461f1` | 5 | 603 |
| Tang Mega 138K Pro audio_music | `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16` | 5 | 9 |
| Tang Nano 9K picotiny | `c3b795799f23de91982be52db4273a8eea100cdb` | 5 | 2 |
| MiSTVGA A5GX Quartus | `6de2899da398524183b22484d996498793a50589` | 3 | 329 |

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 3
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
build/bin/opencdc analyze "$project" --quiet --require-clean --json "$report"
cmake --build build --config Release --target opencdc-macos-app-checked
```
