# macOS Diamond 综合约束导入

基线为本地提交 `08496a3`。Lattice Synthesis Engine 的 LDC 使用 SDC 语法。每个实现可以启用一份 LDC。LSE 也可以将综合时序约束写成供 LPF 合并的偏好。旧版 Diamond 导入器把活动 LDC 列为忽略项。 [LSE 用户指南](https://www.latticesemi.com/-/media/LatticeSemi/Documents/UserManuals/RZ2/LSEUGDiamond311.ashx?document_id=51556#page=27)

OpenCDC 在 LPF 之前读取活动 LDC 中已支持的时序命令。两份文件声明的主时钟名称、目标、周期和波形一致时，保留供 LDC 时序选择器引用的时钟标识，并显示 LPF 位置。冲突仍产生重定义诊断。默认实现中出现多份不同的启用 LDC 时，`PRJ-LDF-LDC` 列出候选并停止导入。已有的文件排除标记和缺失文件诊断同样适用于 LDC。明确选用其他综合工具的实现会将 LDC 列为跳过的文件。Strict CDC 策略为 259。

## 原工程与对照

- GW4302 REU 使用固定提交 `391c1f26c2505b70f76c73d130e8061e5d84b985`、顶层 `REU`、`impl1` 的 LSE 配置及 LCMXO2-640HC-4TG100C。工程原始约束为 `REU.ldc` 和 `REU.lpf`。分析使用 `--blackbox-unknown` 保留无可用模型的 `ODDRXE` 及其覆盖缺口。上游许可证提供 CC BY-NC-SA 4.0 和附有商标条件的 CC BY-SA 4.0 选项。 [固定项目配置](https://github.com/garrettsworkshop/GW4302/blob/391c1f26c2505b70f76c73d130e8061e5d84b985/cpld/REU.ldf) · [上游许可证](https://github.com/garrettsworkshop/GW4302/blob/391c1f26c2505b70f76c73d130e8061e5d84b985/LICENSE)
- OSU Uniboard 使用固定提交 `d643b8b4eaa45654c3fb17dbee4adc31c9444261`、顶层 `UniboardTop`、`impl1` 的 LSE 配置及 LCMXO2-7000HC-4TG144C，约束为 `constraints.ldc` 和 `Uniboard_verilog.lpf`。所核对的上游 README 没有许可证声明，源码仅用于本地对照。该设计的两条既有多驱动诊断仍然阻断严格验收。 [固定项目配置](https://github.com/OSURoboticsClub/Rover_2015_2016/blob/d643b8b4eaa45654c3fb17dbee4adc31c9444261/uniboard/hdl-verilog/Uniboard_verilog.ldf)

| 对照 | 基线 | 修复后 |
|---|---|---|
| GW4302 REU | 识别 `C8M` 和 `PHI2`，两个周期未知 | 周期分别为 122 ns 和 976 ns，保留 22 条跨域路径及黑盒诊断 |
| OSU Uniboard | `clk_12MHz` 周期未知 | 从原 LDC 读取 83 ns，两条既有多驱动诊断仍报告 |
| 最小工程的 LPF 重复声明 LDC 中的 10 ns 主时钟 | 忽略 LDC 中的周期和方向性例外 | 保留 `a → b` 的异步例外，`b → a` 保留为未知 |
| 最小工程的 LPF 改用 12 ns | LDC 仍被忽略 | 报告重定义，旧时钟身份上的路径例外进入核验，`a → b` 保留为未知 |
| 多份活动 LDC 或唯一活动文件缺失 | 跳过 LDC | 分别报告 `PRJ-LDF-LDC` 或缺失文件 |

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[diamond],[ldc],[lpf],[constraints],[sdc-suggest],[clock],[cdc]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 277 项及 5,061 条断言。

完整 CTest 通过 1,077 项，用时 30.71 秒。只读挂载 DMG 后，包内 CLI 复核 REU、Uniboard、主时钟合并、方向性例外、多个启用 LDC 及缺失文件。REU 导出再打开后仍保留两份约束及相同分析结果。Cocoa 后台导出、200 时钟 JSON、800 时钟矩阵以及冲突工程的拒绝检查均通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `66d9b526f1be430d880e38355bc68e8d491c1cea0625a563ee7cf258f367a4ad`。

使用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置和 Cam2DVI 整板。归一化启动时间、运行时间和策略版本 258 到 259 后，110 项的 JSON、诊断顺序、退出码及建议 SDC 均与基线一致。
