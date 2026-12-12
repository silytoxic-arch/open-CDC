# VHDL 实例按需搜索 Verilog 库

Strict CDC 策略 273 将 VHDL 实例引用的库实现纳入分析。原先，只有 VHDL 源文件和 `-y` 目录的工程会进入纯 VHDL 展开流程。即便库中存在实现，实例仍可能成为黑盒，库内的跨域路径也随之缺失。

本次由实际展开的组件和直接实体实例提出搜索请求。已有的 VHDL 实体、显式 Verilog 定义、已绑定模型和显式配置沿用原有绑定。库目录和后缀按 `-y`、`+libext+` 声明顺序搜索。VHDL 基本标识符按 ASCII 忽略文件名大小写，同一目录和后缀存在多个匹配时报告 `FE-LIBRARY-AMBIGUOUS`。Verilog 实例仍按原有规则绑定。新找到的模块可继续引用其他库模块和 VHDL 实体。实际加载的文件进入 `searchedVerilogLibraryFiles` 和项目浏览器。

## 验证

本机 macOS 15.3.1，Apple Silicon，Apple Clang 17，Qt 6.10.3，Release 最低系统版本为 macOS 14.0。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release -R 'cli.strict_cdc_check|Mixed: search VHDL' --output-on-failure
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
```

用 `opencdc analyze bridge.ocdc.json --require-clean --json result.json` 对照本地版本 `6d497cf`。VHDL 顶层在 TX 发起数据，组件 `LIB_CAPTURE` 通过 `Lib_Capture.sv` 调用 `lib_inner.sv` 中的 RX 接收寄存器。旧版报告 0 条路径，严格模式因黑盒返回 5。新版实际读取两个库文件，未解析无关或低优先级的错误 HDL。

| 接收端或库配置 | 新版结果 | 严格退出码 |
| --- | --- | --- |
| 单拍 | 1 条 TX 到 RX 路径，CDC-002 | 5 |
| 两拍，输出第二拍 | 1 条安全路径 | 0 |
| 两拍，输出第一拍 | 1 条违规路径，CDC-002 | 5 |
| 后缀不匹配，默认黑盒 | 0 条路径，警告和未支持 RTL 阻断验收 | 5 |
| 后缀不匹配，未知模块按错误处理 | 展开失败，CDC 未运行 | 1 |
| 区分大小写的 APFS 卷中存在同名大小写变体 | FE-LIBRARY-AMBIGUOUS | 1 |

单元测试另覆盖 VHDL → Verilog → VHDL → Verilog 的多轮搜索、未启用的 generate 分支、缺失末级实例和文件名冲突。在区分大小写的临时 APFS 卷中运行该测试，11 项断言通过。

对照 RGMII、MultiBoot、VHDL 异步 FIFO 和混合语言高级 CDC 工程，路径数依次为 30、0、4、16，严格退出码依次为 5、5、5、3。排除策略版本后，工程信息、展开、RTL、时钟、CDC、诊断、汇总和验收阻断均与旧版一致。上述对照用于检查回归，不能证明未提供实现的黑盒内部安全。

本次仅验证 macOS arm64。未扩展 VHDL 转义标识符绑定，仍受混合语言展开的 16 轮上限约束。

全量 CTest 1,114 项全部通过，用时 50.50 秒。161 项桌面测试串行运行，采样进程峰值为 1，退出后未发现残留的 OpenCDC 桌面进程。
