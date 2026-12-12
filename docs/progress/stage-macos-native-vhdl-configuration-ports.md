# 解析 VHDL 配置规格的端口映射

本阶段以本地提交 `c24c03b` 为基线，版本为 OpenCDC 0.96.1。旧版把带显式绑定端口映射的组件标为未解析。新版先按实例端口映射绑定组件端口，再按配置规格把组件端口接到选定实体。重命名、位置式关联、静态切片、记录字段及保留位序的数组类型转换沿用已有 VHDL 类型和 IR。配置表达式使用规格的声明作用域。实体输入和组件输入各自使用其所属接口的默认值。

绑定检查组件端口的每一位都有实体端口关联，同时检查重叠的实体形式端口、错误的端口方向、类型及位宽。组件输出在实例端接到 `open` 时，配置映射仍可通过该端口连接实例内部的两个实体端口。配置层使用 `use configuration` 或无法保留位映射的转换时仍会产生 Strict CDC 阻断。Strict CDC 使用策略版本 4。端口关联规则参考 [IEEE Std 1076-2019 第 6.5.7.3 节](https://www.0x04.net/~mwk/vstd/ieee-1076-2019.pdf)。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，包含 Qt 和安装树。定向 CLI 用例验证了重命名、切片、数组转换和默认值，并检查了缺失关联、方向错误、重叠和声明作用域。
- 使用固定提交 `d9f123aae1c6022288782668067311f9794da0a2` 的 Open Logic，采用 PSI HDL Library License 1.0。测试顶层 `fixture` 为未改动的 `olo_base_fifo_async` 重命名读写时钟、复位和数据端口，将 8 位读数据分成两段绑定，保留原 profile 的 SDC/Tcl。旧版返回 0 条可分析路径。新版与直接实体实例化的对照均报告 9 条 CDC 路径，IR 逐字节一致，时钟、CDC、验收、RTL 和诊断在统一顶层文件路径后逐项一致。
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**，时钟分析、CDC 路径和验收结论一致，`CDC-UNDRIVEN` 均为 2,860 条。4 个配置的诊断仅有排序差异。
- 通过 arm64 DMG 的原生 Qt 和 CLI 验证 15 个定向用例，另行执行 Open Logic、Cam2DVI 和 Template_MiSTer 冒烟检查。归档包和 DMG 的定向用例报告在去除运行时间字段后逐项一致。应用使用本地 ad hoc 签名，DMG 和归档包的 SHA-256 校验通过。

```sh
cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-configuration-ports-packages"
```
