# macOS 生成时钟主引用回读

基线为本地提交 `db328c7`。现有 `create_generated_clock` 可以通过 `-master_clock` 按名称选择主时钟。旧版建议会把输入 `a[1]` 建议成时钟 `a_1`。原来找不到 `a_1` 的生成时钟在回读后获得了 20 ns 周期，原有两条待审查跨域路径中少了一条。已有生成时钟引用 `a[1]` 时，同一个建议会使原有主时钟绑定失效。

建议导出器复用时钟选择检查来核对已有 `-master_clock` 的字面名称、通配名称和 Tcl 时钟对象。可能改变选择的输入、厂商输出或 RTL 分频时钟改为 `VERIFY` 提示。绑定在同一物理端口的查询仍允许导出，已命名的独立时钟仍可正常读回。Strict CDC 策略沿用 249。

## 回读对照

| 已有主时钟选择 | 候选回读结果 |
|---|---|
| 缺失的 `a_1` 或通配 `a_1*` | 保留未解析主时钟及两条待审查跨域路径 |
| 已匹配的 `a[1]` 或 RTL 分频 `top.pre` | 保留原主时钟绑定 |
| 按端口查询 `[get_clocks -of_objects [get_ports {a[1]}]]` | 保留同一个物理输入位，以 10 ns 的 `TODO` 占位值回读 20 ns 分频周期 |
| 指向已声明时钟的 `[get_clocks A]` | 保留其来源以及 22 ns 的生成时钟周期 |

SURF GTP7 使用固定提交 `f0b5e3a7b5ab191be1cb5f4453e418299181c9d8`、顶层 `Pgp3Gtp7IpWrapper`、`xc7a200t` 速率等级 `-2` 和 6G 收发器 XCI。使用现有物理时钟 SDC 验证副本，并在独立 SDC 中为 `U_RX_PLL/CLKOUT1` 增加一条按候选名称引用接收时钟的生成声明。旧版建议回读将该声明绑定到 2.56 ns 的接收时钟，随后追加的建议分组使 36 条原本未知关系的路径变为异步。修复后保留未解析的 `-master_clock` 诊断及原来的 43 条 CDC 路径，其中 36 条继续显示为关系未知。 [SURF 固定配置](stage-macos-sdc-suggest-clock-periods.md) · [上游许可证](https://github.com/slaclab/surf/blob/f0b5e3a7b5ab191be1cb5f4453e418299181c9d8/LICENSE.txt)

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 187 个用例及 3,247 条断言。

完整 CTest 通过 1,057 项，用时 37.41 秒。只读挂载 DMG 后，包内 CLI、Cocoa、HTML 和 SDC 回读通过七组对照。200 时钟 JSON、800 时钟矩阵及桌面后台导出通过。CLI 和桌面应用的最低部署目标为 macOS 15.0，镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `8427d5b53442d0b09278e858c4c40513951e238285848e69fa3163703f7e4dd4`。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置和 Cam2DVI 整板。排除启动与运行时间后，110 项的分析 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。Cam2DVI 整板包含 243 条 CDC 路径。
