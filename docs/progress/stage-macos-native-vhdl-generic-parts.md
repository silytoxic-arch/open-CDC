# 按子类型展开纯 VHDL 泛型关联

本阶段以本地提交 `e1ab51e` 为基线，版本为 OpenCDC 0.96.1。最小用例以泛型最低位决定是否生成跨时钟连接。旧版把合法的两段关联判为重复，也把无效的 `FLAGS(0) => "1000"` 当作整个向量接受，导致 Strict CDC 返回 `0`。新版用选中部分的子类型求值。整向量、分片以及分片留空后使用默认值的三种写法都展开为相同的 IR，报告从 `top.src` 到 `top.u.q` 的同一条违例路径。错误的实际值返回 `1`。

覆盖完整约束的数组和记录、无约束一维泛型数组的范围推断、静态索引、切片、重叠和默认值。重叠诊断附前一处关联的位置，缺少实际值或默认值时指出泛型声明。值保留为 VHDL 静态类型，记录中的实数字段也可参与展开。缓存键包含推断的数组边界与实数的完整精度，回归验证了内容相同但下界不同的数组，以及显示文本舍入后相同的实数，分别只生成预期的实例路径。泛型的显示文本沿用原有格式。默认值语义参考 [IEEE P1076 工作组的 VHDL-2019 修订 LCS-2016-001](https://www.eda-twiki.org/cgi-bin/view.cgi/P1076/LCS2016_001)。Strict CDC 使用策略版本 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834**，CLI 验证了等效写法、重叠、缺值、越界、类型错误和不同的实例展开。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。独立顶层为 `olo_base_fifo_async`，配置 `Width_g=8`、`Depth_g=16`，保留原 profile 的 SDC/Tcl 约束。将 RAM 实例的 `RamBehavior_g` 从整串 `"RBW"` 改为等效的字符和切片后，时钟分析、7 条 CDC 路径、RTL 统计、诊断和验收逐项一致。故意重叠两段时，新版定位该泛型的两处关联。
- 对照 **109 个固定 SV/VHDL 工程配置**，时钟分析、CDC 路径和验收结论一致，`CDC-UNDRIVEN` 均为 2,860 条。3 个配置的诊断只有排列顺序差异，每条诊断的出现次数一致。
- 只读挂载 DMG 后，包内 CLI 和原生 Qt 通过 10 个定向用例，并分别复验 Open Logic、Cam2DVI 和 Template MiSTer。DMG 和压缩包的定向 JSON 在忽略运行时间字段后相同。镜像完整性、应用的本地临时签名及 SHA-256 校验均通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-generic-parts-packages"
```
