# 混合语言端口绑定和同步器旁路

## 复现

在版本 `75b429f` 上，VHDL 顶层在 TX 域发起信号，Verilog 接收模块在 RX 域使用两拍同步器。输出 `Q` 连接第二拍，`q` 连接第一拍。VHDL 以 `q => q` 连接顶层输出。旧版取第一个忽略大小写后匹配的端口，声明为 `Q, q` 时严格模式通过，换为 `q, Q` 时检出 CDC-002。两次运行只有声明顺序不同。

## 修复

策略 275 在按名称绑定时检查唯一性。遇到多个候选，`FE-MIXED-AMBIGUOUS` 指向 VHDL 连接并列出对应的 Verilog 端口位置。对于 SystemVerilog 打包结构体内的重名字段，附注列出字段名和在端口内的位偏移。此时展开失败，CDC 未执行。

组件的位置连接先选中组件形式端口，再按名称匹配 Verilog 端口。省略组件输入时，其默认值也按名称匹配。两种情况都必须排除歧义。通过 `entity work.name` 直接按位置连接则使用 Verilog 端口序号。无关的重名端口不会阻止分析。

## macOS 验证

本地 macOS 15.3.1 arm64，Apple Clang 17，Qt 6.10.3，部署目标 macOS 14.0。

```sh
cmake --build build --config Release --parallel 6
build/bin/opencdc_tests 'Mixed: a VHDL formal*'
ctest --test-dir build -C Release --output-on-failure -R cli.strict_cdc_check
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
```

使用 `opencdc analyze bridge.ocdc.json --require-clean --json result.json --html result.html` 比对 13 组输入。

| 条件 | 用例数 | 严格退出码 |
| --- | ---: | ---: |
| 组件具名连接两种声明顺序、组件位置连接、直接具名连接 | 4 | 1 |
| 输入端口歧义、组件默认输入歧义、打包字段歧义 | 3 | 1 |
| 唯一第二拍输出、直接按位置接第二拍、唯一字段、无关端口重名 | 4 | 0 |
| 唯一第一拍输出、直接按位置接第一拍 | 2 | 5 |

7 个歧义用例各产生 1 条绑定错误，JSON 标明 CDC 不可用，HTML 包含相同错误码。其余 6 个用例的 CDC 结果与基线一致。第一拍输出均触发 CDC-002。单元测试明确采用 SystemVerilog 2017 解析打包结构体，19 项断言通过。

对照 RGMII、MultiBoot、VHDL 异步 FIFO 和混合语言高级 CDC 工程，路径数依次为 30、0、4、16，严格退出码为 5、5、5、3。排除策略版本后，工程信息、展开、RTL、时钟、CDC、诊断、汇总及验收阻断均与基线一致。验证范围限于 macOS arm64。

全量 CTest 共 1,116 项，全部通过，用时 46.93 秒。161 项桌面测试串行运行，采样进程峰值为 1，测试结束后无残留桌面进程。
