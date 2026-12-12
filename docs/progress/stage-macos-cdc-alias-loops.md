# 识别 CDC 依赖中的连线反馈

基线为本地提交 `4161980`，OpenCDC 0.96.1。寄存器读取由 `a = b` 和 `b = a` 驱动的反馈信号时，原驱动查找在固定步数后返回环路，CDC 丢弃依赖。Strict CDC 在 Verilog 和 VHDL 的最小复现中均返回 `0`。新版在查找中确认重复节点后立即返回环路，CDC 记录截断的连线两端与赋值或端口绑定位置。两个复现均产生一个 `combinational-loops` 阻断并返回 `5`。将反馈改为常量驱动的正常连线链，验收仍返回 `0`。

查找覆盖模块内赋值和层级端口绑定。报告沿用 `GR-COMB-LOOP`、Strict CDC 策略版本 3 和 JSON 格式版本 2。新增明细记录 CDC 图实际追踪到的逐位截断。一组宽向量的反馈赋值可以产生多条记录。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **816/816**。覆盖直接连线环路、跨层级向量环路、无环对照、原有带组合单元的环路和桌面端两端跳转。
- 对照 **109 个固定 SV/VHDL 工程配置**。既有的 34 条组合环路截断逐项一致，诊断、CDC 路径与验收结果一致。
- 512 位 Verilog 反馈样例的 JSON 有 512 条截断，偏移覆盖 `0–511`，HTML 预览显示前 500 条并标注总数。该样例的一次本机 CLI 对照从 0.883 秒降到 0.015 秒。
- 从只读 DMG 运行 Verilog 和 VHDL 的定向 CLI 与原生 Qt 验收，并检查 DE2-115、Template MiSTer 和 Cam2DVI。两种安装产物的定向 CLI 报告一致，DMG 完整性、应用本地临时签名和 SHA-256 校验通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/alias-loop-packages"
```
