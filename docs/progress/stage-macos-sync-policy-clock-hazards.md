# 同步假定下的未验证时钟关系

基线为本地提交 `93f194a`，OpenCDC 0.96.1、Strict CDC 策略 62。开启 `assume_sync` 后，旧版会丢弃由门控、复用切换和异步分频引起的未知关系路径。寄存器和定时输出同时受影响。严格验收仍提示启用了假定策略，报告却缺少对应的跨域端点。

策略 63 在时钟关系模型中记录已知的时序不确定。包括未经验证的门控或复用、生成时钟极性歧义、未验证的分频，以及相互冲突的时钟组。普通未知时钟对可使用项目的同步假定或适用的同周期虚拟时钟规则。已知不确定的时钟对保留寄存器与输出路径，寄存器跨域在 `assume_sync` 下仍得到 CDC-010 待复核标记。有效的显式方向约束继续按所选路径生效。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，921 项 CTest 全部通过。最小案例在 `assume_sync` 下保留门控、复用、异步分频和复用下游分频的 4 条寄存器跨域与 4 条输出跨域，同时应用普通独立时钟对的项目策略。显式 false path 将选中方向标为异步。
- 在原始工程导出的配置中启用 `assume_sync` 后，Gowin Cam2DVI 默认 60 Hz 整板从 7 条路径增至 170 条，恢复 163 条涉及异步控制分频域的未知关系路径，其中 17 条来自摄像头像素时钟。Template MiSTer 从 477 条增至 503 条，新增 26 条涉及 `pll_hdmi_adj.i_clk` 门控域的未知关系路径。
- 使用语料库原有设置对比 SystemVerilog 与 VHDL 的 109 个固定配置，诊断、时钟模型、跨域报告、严格验收判定和建议 SDC 均一致。报告中的严格验收策略编号更新为 63。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。两个包中的 CLI 为四个案例生成相同报告，DMG 的 ad hoc 签名和 Cocoa 应用通过验证。默认策略下，Cam2DVI 整板报告保留 20 个时钟、7,006 个已解析寄存器和 243 条跨域路径。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/sync-policy-packages"
```
