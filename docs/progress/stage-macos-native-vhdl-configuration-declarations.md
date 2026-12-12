# 展开 VHDL 独立配置声明

本阶段以本地提交 `b375438` 为基线，版本为 OpenCDC 0.96.1。旧版直接实例化 `work.sampling` 时忽略配置指定的采样架构，选用后声明的旁路架构并报告 0 条 CDC 路径。新版按配置选择采样架构，报告 `top.src` 到 `top.u.q` 的跨域路径。

配置声明可作为项目顶层、直接实例化或用于组件的 `use configuration`。配置选择的架构和嵌套配置参与展开，支持组件实例列表、`all`、`others`、普通块、静态索引与范围，以及有标签的 if 和 case generate 分支。工程顶层仍保留实体的层级名称，已有约束可以按实体路径匹配。同一架构的不同配置保有各自的绑定。错误的架构、重叠的块配置、无效的 generate 选择器及不存在的配置会报错。覆盖已有配置规格的增量绑定继续触发 Strict CDC 阻断。Strict CDC 使用策略版本 4。配置语法及语义参考 [IEEE Std 1076-2008 第 3.4 与 7.3 节](https://faculty-web.msoe.edu/johnsontimoj/Common/FILES/VHDL_2008.pdf)。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，包括 Qt 和安装树。定向验证包括同架构不同配置、选定的 5 条嵌套跨域路径、独立配置声明的上下文，以及 VHDL 配置顶层跨 Verilog 子模块的路径。
- 使用固定提交 `d9f123aae1c6022288782668067311f9794da0a2` 的 Open Logic，采用 PSI HDL Library License 1.0。工程以 `work.fifo_selected` 选择 `fixture` 的 `rtl` 架构，在配置中绑定未改动的 `olo_base_fifo_async`，保留原 profile 的 SDC/Tcl。旧版返回顶层未找到。新版与直接实例化的对照均报告 9 条 CDC 路径。IR 逐字节一致，层级、时钟、CDC、RTL、验收及诊断在统一源文件路径后逐项一致。
- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。时钟、CDC 路径和验收结论逐项一致，`CDC-UNDRIVEN` 均为 2,860 条。5 个配置的诊断仅有排序差异。
- 通过 arm64 DMG 的原生 Qt 和 CLI 验证 14 个定向用例，并检查 Open Logic、Cam2DVI 和 Template_MiSTer。归档包与 DMG 的定向报告在去除运行时间字段后逐项一致。应用采用本地 ad hoc 签名，DMG 和归档包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-configuration-declarations-packages"
```
