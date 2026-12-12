# 按设计单元解析 VHDL 工作库

本阶段以本地提交 `0b31900` 为基线，版本为 OpenCDC 0.96.1。旧版在全局库表中先找到物理 `work` 库，因而跨库实例中的 `use work.cross_cfg.all` 和包限定名可能指向顶层的同名包。最小用例中，旧版读取了错误的常量并漏报从 `top.src` 到 `top.u.q` 的跨时钟路径，Strict CDC 返回 `0`。新版使用当前设计单元的逻辑库，报告该路径并返回 `5`。子库确实缺包时，新版诊断明确指出库 `ip`。

回归覆盖实体的 `use` 子句、架构中的包限定名、包体从自身逻辑库读取常量，以及顶层、子实例和物理 `work` 分属三个库时的解析。当前作用域中的普通声明仍按词法顺序查找。库名解析参考 [GHDL 的 VHDL 库引用实现](https://ghdl.github.io/ghdl/_modules/pyVHDLModel.html)。Strict CDC 使用策略版本 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，包含 CLI、原生 Qt 和安装树。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。未修改的 `olo_base_fifo_async` 放在逻辑库 `olo`，使用 `Width_g=8`、`Depth_g=16`、原 profile 的 SDC/Tcl 约束。测试顶层 `fixture` 和采样器放入 `work` 后，旧版找不到三个 Open Logic 依赖包。新版的 IR、时钟分析、CDC、RTL、诊断和验收与单库对照一致，保留 FIFO 内部 7 条路径和 2 条采样路径。
- 对照 **109 个固定 SV/VHDL 工程配置**，时钟分析、CDC 路径和验收结论一致，`CDC-UNDRIVEN` 均为 2,860 条。5 个配置的诊断只有排列顺序差异。
- 只读挂载 DMG 后，包内 CLI 和原生 Qt 通过 5 个定向用例，并复验 Open Logic 跨库与单库配置、Cam2DVI 和 Template MiSTer。忽略运行时间字段后，定向用例的 DMG 与压缩包 JSON 一致。镜像完整性、本地临时签名和 SHA-256 校验均通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-work-library-packages"
```
