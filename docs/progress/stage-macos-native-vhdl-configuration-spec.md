# 解析 VHDL 局部配置规格

本阶段以本地提交 `4e6f1a6` 为基线，版本为 OpenCDC 0.96.1。最小用例指定 `for u : stage_gate use entity work.stage_gate(sample);`。旧版略过配置规格，选择最后声明的 `bypass` 架构，Strict CDC 返回 `0`。新版选择 `sample`，报告 `top.src` 到 `top.u.q` 的跨时钟路径并返回 `5`。

配置规格可在当前声明作用域按标签列表、`all` 或 `others` 绑定实体和架构。验证覆盖导入的简单实体名、限定实体名、嵌套块、标签错误、重复绑定、实体缺失和架构缺失。显式 `use open` 作为未解析实例保留。绑定层携带泛型或端口重映射、以及局部规格中的 `use configuration` 会报告 `IR-UNSUPPORTED-CONFIGURATION` 并阻止 Strict CDC 通过。选择器语义参考 [IEEE P1076 工作组草案第 7.3 节](https://www.eda-twiki.org/twiki/pub/P1076/PrivateDocuments/1076-2018-5C.pdf)。Strict CDC 使用策略版本 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，包含 CLI、原生 Qt 和安装树。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。测试顶层 `fixture` 在 `work` 中本地声明组件，再用配置规格绑定 `olo.olo_base_fifo_async(rtl)`。原始 FIFO 源码与原 profile 的 SDC/Tcl 约束保留，参数为 `Width_g=8`、`Depth_g=16`。旧版选择 `work` 中同名的常量实体并报告 0 条路径。新版 IR、时钟分析、9 条 CDC 路径、RTL、诊断和验收与显式实例化对照逐项一致。
- 对照 **109 个固定 SV/VHDL 工程配置**，时钟分析、CDC 路径和验收结论一致，`CDC-UNDRIVEN` 均为 2,860 条。5 个配置的诊断只有排列顺序差异。
- 只读挂载 DMG 后，用包内 CLI 和原生 Qt 验证 14 个定向用例，并复验 Open Logic、Cam2DVI 和 Template MiSTer。忽略运行时间字段后，定向用例的 DMG 与压缩包 JSON 一致。镜像完整性、本地临时签名及 SHA-256 校验均通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-configuration-spec-packages"
```
