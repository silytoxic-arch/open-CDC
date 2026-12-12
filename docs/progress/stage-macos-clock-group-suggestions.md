# 保留现有约束的时钟分组建议

本阶段以本地提交 `accd084` 为基线，构建 OpenCDC 0.96.1。最小工程有三个独立时钟，只有 A 到 B 有 `set_max_delay -datapath_only`。旧版把未知的 A/C 和 B/C 放进同一条三组命令，回读建议时也把 A/B 纳入时钟分组。用寄存器端点限定相同的最大延迟，旧版仍生成这条命令。时钟组的优先级高于最大延迟。[AMD 异步时钟分组建议](https://docs.amd.com/r/en-US/ug903-vivado-using-constraints/Recommended-Asynchronous-Clock-Groups-Constraints?contentId=Oy_ltxk9kiZsh4YrYko8vw)

新版对每条分组命令逐对核对时钟族。一个时钟族包含根时钟及其派生时钟。任何一对已有单向或双向关系的时钟，都会使这两个族退出同一条建议命令。已建模的 `set_max_delay -datapath_only` 按时钟、寄存器和带有效引用的 I/O 端点保留其可能涉及的族。记录为未建模的 `set_min_delay` 或 `set_max_delay` 会暂停生成分组命令，并提示人工检查其作用范围。仍可导出缺少的时钟定义。CLI 同时报出建议覆盖的数量和含未知方向的时钟对总数，HTML 与桌面导出共用同一生成器。建议仍须核对原工具中的时序例外和实际 CDC 结构。

## macOS 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release CTest **841/841** 通过。用例覆盖时钟级方向、寄存器和 I/O 端点、派生时钟族、未建模的最小延迟及回读行为。最小工程回读后，A/C、B/C 成为异步，A/B 两个方向均与导出前一致。
- Loongson Chiplab 固定提交 `810be643c83a47c26c7f06de2c3be652c9f44f73`，Mulan PSL v2。原板为 Artix-7 `xc7a200tfbg676-2`，顶层 `soc_top`。原始 XDC 的时钟例外在旧建议回读后有 **4 个已知方向**被分组覆盖。新版在 7 个含未知方向的时钟对中只建议 `mrxclk_0` 与 `mtxclk_0`，回读只改变该对的两个方向。原工程仍报告 138 条寄存器跨域。[Chiplab XDC](https://github.com/loongson-community/chiplab/blob/810be643c83a47c26c7f06de2c3be652c9f44f73/fpga/loongson/soc_up.xdc#L197)

- 对照 **109 个固定 SystemVerilog/VHDL 工程配置**。时钟、CDC、RTL、展开和 Strict CDC 判定逐项一致，`CDC-UNDRIVEN` 均为 2,860 条。5 个配置的诊断仅有排序差异。
- 在只读挂载的 arm64 DMG 中复测 Chiplab 和两个定向用例。原生 Qt 的 SDC 与 HTML 导出通过冒烟测试，DMG 和归档包中的 CLI 为两个用例生成字节一致的 SDC。Cam2DVI 整板与 Template_MiSTer 的回归通过。应用通过本地 ad hoc 签名校验，DMG 与归档包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/safe-clock-suggestions-packages"
```
