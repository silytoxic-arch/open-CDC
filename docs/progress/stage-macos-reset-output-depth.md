# 异步复位同步链的提前输出

## 复现

基线 27fe48b 能识别三级复位移位链，但只统计级间寄存器读者。第一拍直接引出顶层输出时，严格模式仍返回 0。要求三级同步而引出第二拍也会误通过。数据同步链的输出检查已存在，异步复位链未使用它。

`tests/reference/reset-output-depth/reset.v` 和 `reset.vhd` 给出 Verilog 与 VHDL 的相同结构。原始低有效复位在 1 ns 置位、7 ns 释放，目的时钟在 15、25、35 ns 依次采样。Icarus Verilog 13.0 的独立仿真在 16、26、36 ns 核对三个输出分别经过一次、两次和三次采样后释放。

## 修复

策略 279 复用已有顶层输出的位级依赖索引，逐级核对复位链在达到 minSyncStages 前是否被外部读取。检查覆盖受驱动的双向端口，内部层次端口仍作为连接别名。提前输出保留失败条件与代表端口，交由 CDC-006 判为违规，CDC-002 不判断异步复位。

单个常量数据寄存器在断言与释放值相反或释放值尚未确定、被提前引到输出时，也会纳入复位链检查，避免它藏在另一个正常链使用的字寄存器中。未被外部读取的单拍候选及不发生释放变化的常量输出不因这项检查而新增违规。

输出检查发生在复位路径分组之后。共享寄存器中新发现的失败链优先于原来的正常或待审查代表链。分类时遍历完整的分组成员集合，不局限于首个寄存器或界面中截断的成员清单，保留原来的分组与路径指纹。

既有的多时钟复位正例曾同时公开第一拍和第二拍。本轮保留只公开第二拍的正例，并新增同时公开第一拍的反例，两种捕获时钟的检查仍独立执行。

## 本机验证

macOS 15.3.1 arm64，Qt 6.10.3，Release，部署目标 14.0。下面的普通模式和严格模式退出码一致，错误级 CDC-006 使用已有退出码 3。

| 输出与要求 | 基线 | 修复后 |
|---|---:|---:|
| 第一拍，最低两拍 | 0 | 3 |
| 第二拍，最低两拍 | 0 | 0 |
| 第二拍，最低三拍 | 0 | 3 |
| 第三拍，最低三拍 | 0 | 0 |

Verilog 和 VHDL 的四组对照均符合表格。每个输入在普通与严格模式各执行一次，修复前后路径指纹一致。严格模式的错误报告包含 `violating-paths`，并定位提前读取的顶层端口。

共享字寄存器反例保留两个复位分组，原先均安全，修复后均报违规。只豁免尾级所属的分组时，另一组未审查的共享寄存器仍报 CDC-006，严格返回 3。基线对这个豁免输入返回 5，原因是旧版根本没有命中规则而产生 WAIVER-UNUSED 警告，不是正确发现了提前释放。

四项针对性单元测试共 220 条断言通过，覆盖最低一/二/三级要求、上下两条共享字寄存器链的所有级、逻辑输出的非连续来源位，以及有/无后续可观察级的共享寄存器分组。X/Z 释放值必须保留未验证条件并阻断，常量零输出仍严格通过，未产生误报。

与 27fe48b 对照 RGMII、MultiBoot、VHDL 异步 FIFO 和混合语言高级 CDC。路径数为 30、0、4、16，严格退出码为 5、5、5、3。排除策略版本后，工程信息、展开、RTL、时钟、CDC、诊断、摘要、验收阻断和分析可用性均一致。本轮未重跑全部外部工程语料。

完整 CTest 共 1,127 项，全部通过，用时 46.94 秒。163 项桌面测试串行运行，采样进程峰值为 1，结束后无残留桌面测试进程。

```sh
cmake --build build --config Release --parallel 6
build/bin/opencdc_tests 'Reset output*,Reset groups retain*,Packed reset outputs*'
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
iverilog -g2012 -s release_tb -o reset-release.vvp \
  source/tests/reference/reset-output-depth/reset.v \
  source/tests/reference/reset-output-depth/release_tb.v
vvp reset-release.vvp
build/bin/opencdc analyze source/tests/reference/reset-output-depth/early.ocdc.json \
  --require-clean --json reset-early.json
```

数字仿真验证的是采样次序，不能证明器件 recovery/removal、亚稳态或 MTBF。此前原 Desktop 目录访问偶发超时仍未查明根因。本轮不改变系统文件访问机制，包的工程打开检查使用完整工程的临时目录副本。其他平台继续暂停，仅构建 macOS，不推送 GitHub。
