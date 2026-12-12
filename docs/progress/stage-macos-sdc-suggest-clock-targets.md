# macOS 建议 SDC 的时钟目标回读

以本地提交 `fe2d9cc` 为基线。旧版把显示名称中的每个点都换成斜杠，生成块内的收发器引脚和普通 RTL 分频器 C/Q 引脚因而可能指向不存在的路径。

导出按展开的实例层级构造路径，保留 `bank.ch`、`bank.sub` 等本地实例名。这些时钟声明先核对引脚或网络选择器是否只返回目标位。收发器模型通过已验证的公开输出引脚导出时钟。无法唯一解析的目标会标记待审查，并将相关时钟族从新异步分组建议中排除。Strict CDC 策略沿用 249。

## 真实工程对照

沿用 SURF 固定提交 `f0b5e3a7b5ab191be1cb5f4453e418299181c9d8`，器件为 `xc7a200t`，速率等级 `-2`，使用语料中的 `Pgp3Gtp7IpWrapper` 与 6G 收发器 XCI。独立回读用例从本地 `gtp7.sdc` 副本移除预设分组，保留原时钟声明，并复测含预设分组的原始语料配置。[SURF 配置与许可](stage-macos-generated-clock-query.md)

旧版在该用例建议 `GEN_6G/U_Pgp3Gtp7Ip6G/gt0_rxoutclk_out`，回读时找不到引脚。正确的目标为 `GEN_6G.U_Pgp3Gtp7Ip6G/gt0_rxoutclk_out`。最小回归同时覆盖生成块内的 GTXE2 引脚、分频器 C/Q 引脚和带斜杠的转义实例名。

候选在独立对照中将建议时钟绑定到实际 `gt0_rxoutclk_out` 引脚，保留 43 条跨域路径。带原始分组的配置继续提示复核，保留 43 条路径。普通 RTL 分频器回读后得到 20 ns 周期，黑盒总线对照准确绑定 `clk_opaque[0]`。

Zynq `zynq_math_ip` 的原工程通过 Strict CDC。旧版建议引用模型未公开的 `cpu_1x` 引脚并把该时钟加入异步分组，回读后出现两条未匹配告警，退出码由 0 变为 5。候选提示复核该目标，原工程及回读均返回 0。

Corundum ZCU106 工程回读时，旧版的四条 TX/RX 时钟选择器均未匹配。候选将四条声明绑定到两个收发器的 `gt_rxusrclk2` 和 `gt_txusrclk2` 引脚，并保持 215 条寄存器跨域及 Strict CDC 退出码 3。

## 本机验证

Apple M4（`Mac16,10`）、macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 179 个用例及 2,733 条断言。另对六组定向工程逐项比较 SDC 回读前后的寄存器端点、约束绑定和诊断。

完整 CTest 通过 1,049 项，用时 36.34 秒。

只读挂载 DMG 后，包内 CLI、HTML、Cocoa 和 SDC 回读通过六组用例。200 时钟 JSON 对照、800 时钟关系矩阵及桌面后台报表导出通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及原始 Cam2DVI 整板。排除运行和启动时间后，110 项的分析 JSON、诊断顺序及退出码均一致。102 项的建议 SDC 一致。逐行核对其余八项后，确认四个工程共修正 23 条时钟选择器，其余四个 Zynq 配置将 `cpu_1x` 声明及相关异步分组改为复核提示。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `12cf835eca4cc750c12d459ec72c47f9d95b5c1e8e990e7e9bd944543b648bae`。
