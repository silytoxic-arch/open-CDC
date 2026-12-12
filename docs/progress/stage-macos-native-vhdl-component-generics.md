# 分开解析 VHDL 组件与实体的泛型默认值

本阶段以本地提交 `691f8e1` 为基线，版本为 OpenCDC 0.96.1。旧版对组件泛型省略和显式 `open` 分别在实例所在的内层作用域或实体声明中取值。两个错误选择都掩盖了 `top.src` 到 `top.inner.u.q` 的跨时钟路径，Strict CDC 返回 `0`。新版在组件声明作用域按声明顺序绑定默认值，两例均报告预期违例路径并返回 `5`。显式普通实参继续在调用作用域求值。

默认绑定按名称将组件泛型传给实体，实体独有泛型使用各自的默认值。缺少实际值与默认值的构造返回 `1`，并附泛型声明位置。局部泛型的分片和显式留空按相同的作用域规则绑定，组件输入端口的默认表达式使用已经绑定的局部泛型。测试另涵盖未声明泛型、缺少同名实体泛型及类型不匹配。规则参考 [IEEE P1076 工作组草案的默认绑定规则](https://www.eda-twiki.org/twiki/pub/P1076/PrivateDocuments/1076-2018-5C.pdf)。Strict CDC 使用策略版本 4。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17、Qt 6.8.3。Release CTest **834/834** 通过，涵盖 CLI、原生 Qt 和安装树。
- Open Logic 固定提交 `d9f123aae1c6022288782668067311f9794da0a2`，采用 PSI HDL Library License 1.0。独立顶层为 `olo_base_fifo_async`，使用 `Width_g=8` 和 `Depth_g=16`，保留原 profile 的 SDC/Tcl 约束。对 `olo_private_ram_sdp_nobe` 实例，原始配置与使用同一 `RBW` 默认值的 `open` 变体等效。将组件默认值改成 `WBR` 后，旧版将 `open` 展开为 `RBW`，新版的 IR 与显式指定 `WBR` 的版本逐字节一致。四种配置各有 7 条 CDC 路径。
- 对照 **109 个固定 SV/VHDL 工程配置**，时钟分析、CDC 路径和验收结论一致，`CDC-UNDRIVEN` 诊断均为 2,860 条。3 个配置的诊断只有排列顺序差异，每条诊断的出现次数一致。
- 只读挂载 DMG 后验证包内 CLI 和原生 Qt 的 12 个定向用例，并复验 Open Logic、Cam2DVI 和 Template MiSTer。忽略运行时间字段后，定向用例的 DMG 与压缩包 JSON 一致。镜像完整性、本地临时签名和 SHA-256 校验均通过。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/CPackConfig.cmake -C Release -B "$PWD/native-vhdl-component-generics-packages"
```
