# macOS 指纹豁免索引

以 `2dc877b` 为基线。桌面默认逐路径生成带指纹的豁免。旧流程在每个规则命中和输出跨域中逐条检查整个豁免列表。会话现按指纹组织有效记录，匹配时按原文件顺序合并同指纹记录和通用记录。对没有已验证指纹的路径或输出，只检查通用记录。规则、源、目的、时序例外和到期条件仍由原有选择条件判定。

定向回归覆盖同指纹记录的顺序、较早的通用记录、较早的精确记录、过期记录、指纹相同但源不匹配的记录、未验证指纹和输出跨域。核对首条匹配、命中次数和未使用提示。规则豁免留下的独立协议审查继续由既有回归核验。

## 规模复测

在 Apple M4（`Mac16,10`、32 GiB、macOS 15.3.1）上运行 arm64 Release 构建，使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

规模用例各自实例化 1,000 或 16,000 个双时钟模块。每个模块在时钟 A 下将输入寄存到发射寄存器，在时钟 B 下采样发射寄存器与本域输入的与运算。工程将两时钟声明为异步，输入延迟绑定到各自的时钟。基线无豁免时，每个实例报告一条 CDC-001。收集这些路径的指纹，以与路径相反的次序写入同等数量的单路径豁免。

```sh
/usr/bin/time -l opencdc analyze lanes-16000/project.ocdc.json --quiet --require-clean
opencdc analyze lanes-16000/project.ocdc.json --quiet --require-clean --json result.json
```

预热后交替运行两版各三次。下表使用中位数。豁免阶段包含读取豁免文件、匹配记录和统计，峰值 RSS 使用十进制 MB。

| 路径和指纹豁免数 | 基线豁免阶段 / CLI 全程 / 峰值 RSS | 新版豁免阶段 / CLI 全程 / 峰值 RSS |
|---|---:|---:|
| 1,000 | 0.007 s / 0.02 s / 24.59 MB | 0.004 s / 0.01 s / 25.13 MB |
| 16,000 | 1.240 s / 1.43 s / 194.15 MB | 0.370 s / 0.56 s / 202.64 MB |

16,000 条豁免用例的应用阶段耗时下降 70.2%，CLI 全程下降 60.8%，实测进程峰值 RSS 增加 8.49 MB。两种规模均通过 Strict CDC 策略 223，每条豁免恰好使用一次。排除开始时间、总耗时和阶段耗时后，完整 JSON 与基线逐字节一致。上述加速针对有指纹的记录，通用记录仍按各自的选择条件匹配。

## 固定 HDL 语料

对照现有 SystemVerilog 和 VHDL 脚本中的 109 个本地锁定配置，以及 Cam2DVI 整板网表。两版以相同的工程和目标运行 `opencdc analyze --quiet --require-clean --json … --suggest-sdc …`。110 个配置的 CLI 退出码、排除时间字段后的完整 JSON、诊断顺序和建议 SDC 均一致。Chiplab、NES MiSTer 和 Cam2DVI 分别报告 138、743 和 243 条 CDC 路径。

## 本机回归与交付

```sh
cmake --build build --config Release --parallel 4
build/bin/opencdc_tests '[waiver]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
codesign --verify --deep --strict /path/to/OpenCDC.app
shasum -a 256 -c SHA256SUMS
```

25 个豁免定向用例、343 条断言及完整 CTest 的 1,011 项均通过。DMG 完整性、应用签名和 SHA-256 检查通过。CLI 与桌面主程序均为 arm64，最低部署目标 macOS 15.0。

只读挂载 DMG 后，包内 CLI 和 Cocoa 应用都通过带 1,000 条指纹豁免的工程验收。包内 CLI 生成的完整报告与归一化基线一致，并用未豁免违规的用例核对严格验收拦截。包内桌面通过时钟矩阵的方向和重置测试，以及后台导出和输入保护测试。

DMG 的 SHA-256 为 `a10c5f7b0a6ad1a373a6148ff50219e2a7e4d51cd0ee91a0b263cf9b487c3bdf`。
