# Quartus 引脚搜索的层次范围

基线为本地提交 `d30fe34`，版本为 OpenCDC 0.96.1。旧版的默认 `get_pins {*|d}` 跨层匹配，同时 `get_pins -hierarchical {nested|d}` 漏掉深层实例的局部名称。缩减工程据此跳过输入延迟，严格验收退出码为 5。[Quartus 引脚搜索模式](https://docs.altera.com/r/docs/683432/26.1/quartus-prime-pro-edition-user-guide/get_pins-quartus-sdc)

Strict CDC 策略 24 默认逐层匹配完整名称。递归模式在各层匹配局部单元和引脚名称，返回完整身份。兼容模式允许通配符跨越 `|`，包括直接查询匹配完整寄存器引脚名称的模式。缩减工程恢复输入延迟，严格验收退出码变为 0。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**872/872 项 CTest** 通过。用例验证逐层匹配、递归局部匹配、跨层兼容通配、越级递归查询为空、返回完整名称，以及递归查询只生成异步清零端点。
- 使用 ADI HDL 提交 `c9a501d87a420d2e28aa9d931557bdb4122f3c4f` 的原始 `ad_rst.v` 和 `up_rst_constr.sdc`。缩减包装中的 `get_pins -hierarchical {rst_sync|prn}` 现命中置位引脚。原约束请求的 `CLRN` 仍未匹配，源 RTL 对该寄存器执行异步置位，缺少可验证的综合引脚映射。[ADI 重置 HDL](https://github.com/analogdevicesinc/hdl/blob/c9a501d87a420d2e28aa9d931557bdb4122f3c4f/library/common/ad_rst.v#L49) · [ADI Quartus 约束](https://github.com/analogdevicesinc/hdl/blob/c9a501d87a420d2e28aa9d931557bdb4122f3c4f/library/intel/common/up_rst_constr.sdc#L35)
- 完整 MiSTVGA 使用提交 `6de2899da398524183b22484d996498793a50589`，Arria V GX `5AGXFB3H4F35C4`，顶层 `a5gx_mistvga_top`。兼容模式仍命中原 PLL 别名，`ssram_clk_out` 为 10 ns。841 个寄存器归域、316 条 CDC 路径、诊断集合和严格验收退出码 3 与基线一致。
- 比较了 **109 个工程配置**，时钟模型、CDC 路径与严格验收结论均与基线一致。3 个配置仅改变诊断顺序，两版均报告 2,860 项 `CDC-UNDRIVEN`。
- arm64 DMG 和 tar.gz 均通过 SHA-256 校验，包内 CLI 与本机构建逐字节一致。DMG 原生 Cocoa 应用通过临时签名校验，四项正反用例的严格验收结果与包内 CLI 一致。Cam2DVI 默认 60 Hz 配置与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/quartus-pin-search-packages"
```
