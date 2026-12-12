# 0.96.1 候选增量：异步复位释放

基线是 PR #8 的 `106a92a0a477897d6ca9f6e9e172de424cfa8f27`，实现与回归提交是 `42e9b50cc1b22b6d950a08b2604b27b53a78fc38`。CDC-006 继续用于异步复位，严格验收复用策略版本 2 的路径违规和未验证条件门禁。

## 独立参考

`tests/reference/reset-release/reset.v` 和 `release_tb.v` 使用 Icarus Verilog 13.0 独立运行。原始低有效复位在 1 ns 有效，在 7 ns 释放，目的时钟在 15 ns 和 25 ns 采样。正常复位链在第二次采样后释放。把第二级的异步复位置位值写反，原始复位有效时输出错误释放；第二级以相反极性解释相同输入时，原始复位释放后输出仍停在复位状态。把正确及错误的两条链合在同一个字寄存器时，错误链的输出仍会提前释放。

```sh
iverilog -g2012 -s release_tb -o /tmp/opencdc-reset-release.vvp \
  tests/reference/reset-release/reset.v tests/reference/reset-release/release_tb.v
vvp /tmp/opencdc-reset-release.vvp
ctest --test-dir build/macos-cli -R '^cli\.strict_cdc_check$' --output-on-failure
```

| 用例 | 基线严格退出 | 候选严格退出 | 候选路径状态 |
|---|---:|---:|---|
| 等价的低有效和反相高有效复位，级间数据也反相 | 0 | 0 | 安全 |
| 第二级的异步复位值等于释放值 | 0 | 3 | CDC-006 违规 |
| 同一复位信号的有效极性相反 | 0 | 3 | CDC-006 违规 |
| 两条链共享一个字寄存器，较高位的复位链有缺陷 | 0 | 3 | CDC-006 违规，报告列出 `stages[1]` 与 `stages[3]` |
| 两级组合复位来源相同，断言表达式不同 | 0 | 5 | CDC-006 待审查，两条路径均有未验证条件 |

五个用例的路径指纹在基线和候选中一致。退出 3 使用已有的错误级规则退出码；退出 5 表示严格验收拒绝通过。

## 分析范围

同步器查找保留原有结构识别。必要条件另外比较有效复位极性，并逐位检查异步复位值与沿链传播的释放值。链内的数据反相计入释放值。各级直接使用同一位信号时，跨层次别名和反相连接可进行等价比较。使用同一组合驱动时，分析比较该驱动及其有效极性。无法证明断言表达式等价或无法确定释放值时，报告标记为待审查。多个候选链共用同一寄存器时，报告优先显示失败链，其次是待审查链。

本轮验证 RTL 的断言值和按目的时钟采样的释放顺序。器件的 recovery/removal、物理实现及 MTBF 需要独立的时序或器件证据。

## 工程验证

macOS Debug CLI 通过 713/713 项 CTest，Release Qt 通过 726/726 项，含 GUI、安装与严格验收。对改动涉及的 CDC 与规则翻译单元启用 AddressSanitizer 和 UndefinedBehaviorSanitizer 后，严格验收脚本通过。SystemVerilog 和 VHDL 语料分别通过 59 项及 49 项检查。Intel Arria V RX 的四条恢复时钟交叉仍独立识别。

对照 106 个固定工程配置的路径指纹、普通模式退出码和 CDC 统计均一致。路径状态只在七个 MiSTer 配置中改变，每个配置有一条 `altera_std_synchronizer` 的异步复位路径从安全变为待审查。该数据同步器的输入来自锁相环锁定状态，当前模型无法证明它是复位链所需的固定释放值。

在 macOS 15.3.1（Apple Silicon，Apple Clang 17.0.0）对每个 Release 组合运行一次 `--require-clean`。四次均因基准中有意加入的违规返回 3，同时保留相同的寄存器与路径数。测量时有其他回归任务在运行，表中 RSS 为十进制 MB。

| 输入 | 寄存器 / CDC 路径 | 基线耗时 / 峰值 RSS | 候选耗时 / 峰值 RSS |
|---|---:|---:|---:|
| soc_100k | 102,378 / 17,788 | 0.74 s / 354.75 MB | 0.80 s / 364.77 MB |
| soc_1m | 1,023,456 / 177,745 | 25.19 s / 2,517.30 MB | 23.72 s / 2,541.78 MB |

## 回归入口

```sh
ctest --test-dir build/macos-cli --output-on-failure --no-tests=error --parallel 5
ctest --test-dir build/macos-gui --output-on-failure --no-tests=error --parallel 4
bash tools/ci/sv-corpus.sh build/macos-gui/bin build/corpus-sv
bash tools/ci/vhdl-corpus.sh build/macos-gui/bin build/corpus-vhdl
bash tools/ci/intel-rx-corpus.sh build/macos-gui/bin build/intel-rx-corpus
```
