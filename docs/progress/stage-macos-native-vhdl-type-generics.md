# 按实际子类型区分 VHDL 类型泛型实例

本阶段以本地提交 `8d30c98` 为基线，版本为 OpenCDC 0.96.1。最小用例在两个块中分别声明同名的 1 位和 8 位子类型。旧版共用首个实例的展开结果，只连接了第二个实例的最低位。新版保留 1 位和 8 位两条路径，宽路径命中 `CDC-003`，CLI 返回 `3`，与使用不同名称的旧版对照一致。

展开缓存使用类型声明在前端中的实际标识。同一子类型可继续复用同一份展开结果，同名的独立记录类型各保留自己的字段。实体和组件支持命名子类型、子类型属性、内联标量范围和数组约束。项目配置可以为顶层传入命名类型。缺省、`open` 及数字实参的三个反例由旧版返回 `0` 改为新版以 `VHDL-GENERIC-MAP` 返回 `1`，并附泛型声明位置。类型实参规则参考 [IEEE P1076 工作组草案](https://www.eda-twiki.org/twiki/pub/P1076/PrivateDocuments/1076-2018-5C.pdf)。Strict CDC 使用策略版本 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，包含 CLI、原生 Qt 和安装树。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。测试顶层 `fixture` 在逻辑库 `olo` 中实例化原始 `olo_base_fifo_async`，采用 `Width_g=8`、`Depth_g=16` 和原 profile 的 SDC/Tcl 约束，并把 FIFO 输出接入两个类型泛型寄存器。FIFO 内有 7 条 CDC 路径，FIFO 到采样寄存器另有 2 条。同名用例的宽路径由旧版的 1 位恢复为 8 位。新版 IR、时钟、CDC、RTL、诊断和验收与不同名称的对照一致。
- 对照 **109 个固定 SV/VHDL 工程配置**。时钟分析、CDC 路径和验收结论一致，`CDC-UNDRIVEN` 均为 2,860 条。5 个配置的诊断只有排列顺序差异。
- 只读挂载 DMG 后验证包内 CLI 和原生 Qt 的 11 个定向用例，并复验 Open Logic、Cam2DVI 和 Template MiSTer。忽略运行时间字段后，定向用例的 DMG 与压缩包 JSON 一致。镜像完整性、本地临时签名和 SHA-256 校验均通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-type-generics-packages"
```
