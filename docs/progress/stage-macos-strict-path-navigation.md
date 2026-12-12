# 从 Strict CDC 阻断项定位跨域路径

基线为本地提交 `93f5b14`，OpenCDC 0.96.1，Strict CDC 策略版本 3。原桌面报告能定位诊断类阻断项。路径和输出跨域的计数需要到相应视图手动查找。

**View paths** 按验收条件显示时钟关系未知、协议未验证、需要审查、存在潜在风险或存在违规的路径。**Clear blocker filter** 恢复之前的时钟、状态、同步器、时序例外和文本筛选。**View outputs** 打开未豁免的输出跨域。HTML 报告链接到已显示的首条匹配路径或未豁免输出。路径条数上限导致全部匹配路径被省略时，报告给出提示。没有明细记录的汇总项继续显示计数和原因。Strict CDC 的判定条件保持为策略版本 3。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3，项目告警作为错误。Release CTest **807/807**。测试覆盖所有链接类型、已有筛选冲突与恢复、路径选择、豁免输出以及 HTML 路径条数限制。
- DE2-115 的原始工程仍报告 16 条 CDC 路径。逐项核对了 4 条待审查路径、2 条潜在风险路径、7 条协议未验证路径的匹配和 HTML 链接。上述分类可以重叠。包含两条输出跨域且其中一条已豁免的示例，在原生 Qt 中只显示一条参与阻断的输出。
- 在 **109 个固定 SV 和 VHDL 工程配置**上，对照上一安装包运行 `--require-clean`。验收、诊断、时钟、展开、RTL、CDC 和汇总 JSON 逐项一致。
- 在只读 DMG 中运行原生 Qt 和 arm64 CLI，五个定向用例与 DE2-115 核对通过。Cam2DVI 对照上一构建保持 20 个时钟、7,006 个归域寄存器和 226 条 CDC 路径。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "${PWD}/strict-path-navigation-packages"
```
