# 混合语言位置参数

## 复现

在本地版本 `9d34477` 上，Verilog 接收模块同时声明参数 `P` 和 `p`，用 `P` 选择第一拍或第二拍输出。VHDL 顶层直接以位置关联传参。旧版先把参数名转成小写，因此 `(1,0)`、`(0,1)`、`(1,open)` 和 `(open,1)` 都误报重复关联，严格退出码为 1。具名 `p => open` 则跳过了歧义检查，返回 0。

## 修复

策略 276 对 VHDL 直接实体实例的位置关联使用 Verilog 参数声明顺序，保留精确拼写。包装模块优先使用精确参数名，展开请求标识也区分大小写。因此同一设计中的 `P=1` 和 `p=1` 不会复用错误配置。

具名关联继续要求忽略大小写后只有一个候选。包括 `open` 在内的关联都会验证参数唯一性及重复关联。组件的泛型位置仍先选择 VHDL 形式泛型，再通过名称匹配 Verilog 参数。

## 本机验证

macOS 15.3.1 arm64，Apple Clang 17，Qt 6.10.3，部署目标 14.0。

```sh
cmake --build build --config Release --parallel 6
build/bin/opencdc_tests 'Mixed: positional Verilog*'
ctest --test-dir build -C Release -R 'cli.strict_cdc_check|Mixed: positional Verilog' --output-on-failure
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
```

对照运行 `opencdc analyze bridge.ocdc.json --require-clean --json result.json`。

| 直接关联 | 新版结果 | 严格退出码 |
| --- | --- | ---: |
| `(0,1)`、`(open,1)` | 第二拍输出，1 条安全路径 | 0 |
| `(1,0)`、`(1,open)` | 第一拍输出，CDC-002 | 5 |
| `P => 1`、`p => open` | 具名匹配有歧义，CDC 未执行 | 1 |

25 条单元测试断言通过，覆盖位置关联、open、两个配置独立展开和位置 open 与具名重复关联。CLI 同一工程中包含两种配置，检出 2 条路径，恰好一条安全、一条 CDC-002 违规，严格退出码为 5。

对照 RGMII、MultiBoot、VHDL 异步 FIFO 和混合语言高级 CDC 工程，路径数为 30、0、4、16，严格退出码为 5、5、5、3。排除策略版本后，展开、RTL、时钟、CDC、诊断、工程信息、摘要和验收阻断与基线一致。

全量 CTest 1,120 项全部通过，用时 47.83 秒。162 项桌面测试串行运行，采样进程峰值为 1，结束后无残留桌面进程。
