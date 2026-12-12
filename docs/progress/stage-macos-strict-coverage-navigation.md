# 从 Strict CDC 阻断项定位分析覆盖缺口

基线为本地提交 `dde6d7e`，OpenCDC 0.96.1，Strict CDC 策略版本 3。原桌面时钟视图把恒定时钟寄存器和未归域寄存器放进同一组，验收只统计后者。HTML 报告缺少用于定位未归域寄存器的明细表。

**View registers** 直接展开未归域寄存器组。名称、原因和源位置来自同一分析结果，双击条目可打开源文件。桌面每批加载最多 500 条，恒定时钟寄存器独立显示。HTML 列出前 500 条未归域寄存器并标注总数。**View stage** 定位到首个未完成的阶段。**View RTL details** 定位到未建模 RTL 明细，桌面中的源位置可以直接打开文件。Strict CDC 判定和 JSON 报告格式保持一致。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3，项目告警作为错误。Release CTest **809/809**。含 501 条未归域、1 条恒定时钟和 1 条已归域寄存器的工程验证了桌面加载第 501 条、HTML 明细上限，以及具体源码行。另用失败的分析阶段和未建模 RTL 验证了两个入口。
- Template_MiSTer 固定提交 `e901a9fa6548f4eb024619357b89d48be94fd9f8` 的原始 QPF 工程核对了 50 条未归域寄存器的 HTML 明细与原生 Qt 源码导航。MiSTVGA 的 392 条恒定时钟记录均未列入未归域明细。NonTrivialMIPS 固定提交 `8e83643c22a3ba7612a9bb9cec93292dad618ab5` 的 Loongson SoC 工程核对了 1 条未建模 RTL 的报告链接和源码定位。三组 CLI 的分析数据和验收均与上一安装包一致。
- 对照 **109 个固定 SV 和 VHDL 工程配置**的 `--require-clean` JSON，诊断、展开、时钟、RTL、CDC、汇总和验收逐项一致。
- 在只读 DMG 中执行四个定向用例以及 DE2-115 和 NonTrivialMIPS 的原生 Qt 自检。包内 CLI 的报告与压缩包 CLI 一致。Cam2DVI 对照保持 20 个时钟、7,006 个归域寄存器和 226 条路径。DMG 完整性、应用本地临时签名、包内使用说明和两份包的 SHA-256 均通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/strict-coverage-navigation-packages"
```
