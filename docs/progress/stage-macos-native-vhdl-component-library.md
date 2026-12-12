# 按声明库解析 VHDL 组件的默认绑定

本阶段以本地提交 `d4049c4` 为基线，版本为 OpenCDC 0.96.1。组件在 `ip` 库的包中声明，由 `work` 库实例化。旧版选中 `work` 的同名实体，输出被固定为常量，Strict CDC 返回 `0`。新版选中 `ip` 的实现，报告 `top.src` 到 `top.u.q` 的跨时钟路径并返回 `5`。

默认绑定先检查通过 `use` 引入的唯一同名实体，再检查组件声明所在的逻辑库。命名导入、通配导入、局部导入、重复导入和多个可见候选均有回归用例。前两步未找到实体时，保留生成型综合 HDL 的唯一跨库候选兼容规则。多个候选无法决定绑定时，报告 `IR-UNRESOLVED-INSTANCE` 并阻止 Strict CDC 通过。默认绑定规则参考 [IEEE P1076 工作组草案第 7.3.3 节](https://eda-twiki.org/twiki/pub/P10761/WorkingGroupDocumentsPrivate/P1076-2008-conditional.pdf)。Strict CDC 使用策略版本 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，包含 CLI、原生 Qt 和安装树。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。测试顶层 `fixture` 在 `work` 库引用 `olo` 库中声明的组件，使用未改动的 `olo_base_fifo_async`、`Width_g=8`、`Depth_g=16` 和原 profile 的 SDC/Tcl 约束。加入仅输出常量的 `work` 同名实体后，旧版报告 0 条路径。新版的 IR 和全部 9 条 CDC 路径与显式实例化 `olo.olo_base_fifo_async` 的对照一致。
- 初次只按 VHDL 可见性绑定时，MiniZED Math IP、S7 MIPI MicroBlaze、Zybo Sobel 和 Pynq-Z2 AXI NeoPixel 的 Vivado 生成封装出现未绑定组件。恢复唯一候选兼容规则后，这四个工程与基线逐项一致。最终对照 **109 个固定 SV/VHDL 工程配置**，时钟分析、CDC 路径和验收结论一致，`CDC-UNDRIVEN` 均为 2,860 条。6 个配置的诊断只有排列顺序差异。
- 只读挂载 DMG 后验证包内 CLI 和原生 Qt 的 9 个定向用例，另复验 Open Logic、Cam2DVI 和 Template MiSTer。忽略运行时间字段后，定向用例的 DMG 与压缩包 JSON 一致。镜像完整性、应用的本地临时签名及 SHA-256 校验均通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-component-library-packages"
```
