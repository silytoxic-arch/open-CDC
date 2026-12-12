# 混合语言模块名称歧义

VHDL 基本标识符不区分大小写，Verilog 模块名区分大小写。旧版把同一个 VHDL 名称对应的候选存成一个字符串，后加入的定义会覆盖已有定义。即使库文件唯一，该文件也可能包含两个匹配的模块。

## 复现与修复

以本地构建 `a6cb4dc` 为基线。顶层 VHDL 实例 `u : LIB_CAPTURE` 接收 TX 域信号。Verilog 的 `LIB_CAPTURE` 将 RX 第一拍送到输出，`lib_capture` 将第二拍送到输出。两者放在同一文件时，旧版按排序结果选取了后者。交换声明次序仍显示安全，严格模式返回 0。

策略 274 保留所有已加载的候选。在实际展开的 VHDL 实例需要跨语言绑定时检查唯一性。遇到歧义，`FE-MIXED-AMBIGUOUS` 指向实例，附注列出候选声明位置。可通过唯一命名的 Verilog 包装模块显式选定目标。文件名冲突仍由 `FE-LIBRARY-AMBIGUOUS` 单独诊断。本次没有改变未找到模块时的黑盒策略，也没有改变端口和泛型名称的匹配规则。

## macOS 验证

macOS 15.3.1 arm64，Apple Clang 17，Qt 6.10.3，最低系统版本 14.0。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --output-on-failure -R 'Mixed: only active|cli.strict_cdc_check'
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
```

对同一顶层运行 `opencdc analyze bridge.ocdc.json --require-clean --json report.json --html report.html`。

| 已加载的实现 | 严格退出码 | 结果 |
| --- | --- | --- |
| 仅第一拍输出 | 5 | CDC-002，1 条违规路径 |
| 仅第二拍输出 | 0 | 1 条安全路径 |
| 同时存在，通过普通源文件、`-v`、`-y` 或反向声明加载 | 1 | 实例和两个声明均可定位，CDC 未运行 |
| 两个无关定义仅大小写不同，目标唯一 | 0 | 1 条安全路径 |
| 缺少实现 | 5 | 保留黑盒，警告和未支持 RTL 阻断严格验收 |

单元测试覆盖直接实体实例、本地 VHDL 实体优先和混合工程中的 Verilog 精确绑定。CLI 测试覆盖 VHDL 组件通过库搜索加载两个候选，以及 JSON 和 HTML 中的诊断。

与基线逐项比对 RGMII、MultiBoot、VHDL 异步 FIFO 和混合语言高级 CDC 工程。路径数分别为 30、0、4、16，严格退出码为 5、5、5、3。除策略版本外，工程信息、展开、RTL、时钟、CDC、摘要、诊断与验收阻断一致。此次仅验证 macOS arm64。

全量 CTest 共 1,115 项，全部通过，用时 47.52 秒。161 项桌面测试串行执行，采样进程峰值为 1，结束后无残留桌面进程。
