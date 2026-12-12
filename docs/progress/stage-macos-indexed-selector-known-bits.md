# macOS 动态下标的已知位

以 `19a9abc` 为基线，将 Strict CDC 更新到策略 205。按位追踪动态读取和写入时，用已有的常量证明筛选下标的可达编码。已知位可出现在任意位置，读取保留范围方向、有效重叠和起点调整，写入保留未覆盖的原值。筛选结果同时用于 CDC 路径、位指纹和协议依赖分析。

出现已证明的 X/Z 时，沿用原有的保守下标分析。其余未证明位按各位独立变化处理。对于超过 64 位的有符号下标，已知高位可约束可表示的地址，改变读写有效性的运行时符号位仍参与跨域分析。结果整体较宽时，沿用有界汇总。

## 定向验证

| 用例 | 策略 204 | 策略 205 |
|---|---|---|
| SystemVerilog 升序打包切片，下标补零后采样同域位 | 1 条跨域 | 通过 |
| SystemVerilog 下标中间位固定，或符号高位固定，采样同域位 | 各 1 条跨域 | 均通过 |
| 经子实例按奇数地址写入切片，采样位只受同域数据影响 | 1 条跨域 | 通过 |
| VHDL `to_integer` 读取补零下标，只能访问同域元素 | 1 条跨域 | 通过 |
| 可达的数据位、写入值或下标运行时位真正跨域，包括 65 位带符号下标 | 各 1 条跨域 | 五个对照各保留 1 条跨域 |
| 已知位使所有地址越界 | 1 条跨域 | 无跨域，按 `out-of-range-indexed-reads` 阻断 |

IR 单测枚举三位下标的 27 种已知位组合及其匹配的二进制值。固定读写逐位结果用于核验候选数量和双向遍历，覆盖升降序、有符号及无符号下标、部分重叠和多种元素位宽。

## 固定工程差异

用策略 204 的本地 DMG 与策略 205 对照运行 109 个固定工程配置。严格验收判定、建议 SDC 和 1,352 条未驱动依赖诊断均一致。仅 ao486 MiSTer 的 CDC 路径详情变化。

ao486 MiSTer 的 `ao486.qpf` 使用提交 `628ddbcb101f836812981b06367b5080161fad4f`，顶层为 `sys_top`，器件为 Cyclone V `5CSEBA6U23I7`，保留原始 `ao486.sdc` 和 `sys/sys_top.sdc`。仓库的许可证将 `rtl` 列为 BSD。共 1,579 条路径的指纹和时钟对一致，两路 UART 的六条 FIFO 错误标志跨域仍报告原有规则。I/O 总线按 `{cnt, 3'b000}` 把读取的字节写入 `cpu_read_data`，该地址只能落在字节边界。以 UART 1 的 `U32a.Q0` 为例，这个汇合点的关联路径由五条收窄到一条。 [许可证](https://github.com/MiSTer-devel/ao486_MiSTer/blob/628ddbcb101f836812981b06367b5080161fad4f/LICENSE) · [总线读取逻辑](https://github.com/MiSTer-devel/ao486_MiSTer/blob/628ddbcb101f836812981b06367b5080161fad4f/rtl/soc/iobus.v#L89) · [UART 错误标志](https://github.com/MiSTer-devel/ao486_MiSTer/blob/628ddbcb101f836812981b06367b5080161fad4f/rtl/soc/uart/gh_uart_16550.vhd#L850)

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。离线 Release 构建通过全部 999 项 CTest，其中包括跨实例显式 X 下标的原有保守分析用例。

DMG 通过镜像校验和应用签名检查。包内 CLI 和 Cocoa 应用均通过同域用例并拦截真实跨域用例，两个 Mach-O 的部署目标均为 macOS 15.0 arm64。复制到本机后复核了 SHA-256。

SystemVerilog 和 VHDL 工程回归分别通过 65 项和 49 项检查，原有断言全部通过。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
