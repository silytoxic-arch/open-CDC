# 豁免审计拒绝带有分析错误的结果

基线为本地提交 `a6fbeaf`，OpenCDC 0.96.1、Strict CDC 策略 152。最小工程包含一条已审查的单比特跨域。清单加入缺失的约束文件后，分析仍能产生部分 CDC 结果和一条命中豁免。Strict CDC 因 `CON-OPEN` 返回 1，但基线的 `waivers --fail-on unused,invalid` 仍输出 `Audit   : passed`，返回 0 并生成 JSON。

候选版先核对分析错误和 CDC 结果是否可用。若 HDL、约束或其他分析环节有错误，审计打印原始诊断并返回 1，停止发布审计结论、命中数及 JSON。能够完成分析时，`--fail-on` 继续按选择的豁免状态返回 4，未豁免的规则违规仍可由独立的 Strict CDC 门禁检查。

专项测试覆盖有效审计、已有部分 CDC 结果的缺失约束、同时存在分析错误和豁免文件错误，以及无法生成 CDC 结果的 HDL 解析错误。两个失败分支均核对了源诊断和退出码，新报告路径上没有生成可能误读的结果。有效审计继续记录豁免命中数。

## 真实工程复现

使用 Sipeed TangMega-138KPro-example 固定提交 `d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16`，仓库根许可证为 Apache-2.0，器件为 `GW5AST-LV138FPG676AES`。使用原 DVI TX 网表、已有 `cam2dvi_tx` 封装和派生时钟约束。临时工程清单额外列出一个缺失的 `missing-board.xdc`。[固定板级工程](https://github.com/sipeed/TangMega-138KPro-example/tree/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/cam2hdmi_alt/cam2dvi) · [许可证](https://github.com/sipeed/TangMega-138KPro-example/blob/d3cebf1703f1bcd06dca8a53bf2b660c86a5ec16/LICENSE)

基线的 Strict CDC 已因 `CON-OPEN` 阻断，豁免审计却通过。候选审计报告缺少的约束文件并返回 1。最小工程使用完整约束时，新旧审计均返回 0，已审查的豁免各命中一次。

在固定语料的 98 个默认目标配置上对比 `waivers --fail-on unused,expired,invalid`。93 个继续通过，2 个继续返回 1，3 个 BrianHG-DDR3 配置由通过改为返回 1。三份工程均有两条 `CON-PARSE`，原因是原 SDC 对输入端口 `HDMI_TX_INT` 设置输出延时。退出码一致的配置所生成的审计 JSON 一致。[固定的 DECA 约束](https://github.com/BrianHGinc/BrianHG-DDR3-Controller/blob/a2b1746fe97a9f1b77a3682afc05701437f8a9c7/BrianHG_DDR3_DECA_GFX_DEMO_v16_2_LAYERS/BrianHG_DDR3_DECA.sdc#L82-L83)

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误。936 项本机 CTest 全部通过。

只读挂载 DMG 后，用包内 CLI 复核四个审计场景，并用 Cocoa 打开有效项目。完整解包 TGZ 后，再复核缺失约束时的审计退出码和桌面启动。两包验证 arm64 架构、应用本地 ad hoc 签名和 SHA-256。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release -R '^(cli\.waiver_audit|cli\.waiver_tutorial|cli\.strict_cdc_check)$' --output-on-failure --no-tests=error
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/waiver-audit-analysis-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/waiver-audit-analysis-packages"
```
