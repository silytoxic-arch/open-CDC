# macOS 查表时钟追踪

以 `0a7160f` 为基线，将 Strict CDC 更新至策略 209。时钟选择地址来自查表时，分析递归核对查表地址及该输出位的可达数据。所有可能地址均能提供有效二值数据，才继续追踪下一级选择。部分打包切片中，实际使用的位可以单独获得二值证明，读到补位的地址仍待核验。

查表的整个读取在所有可能地址下均有效，且某一位的所有可达值均相同，可以沿该常量继续分析。常量证明与下标证明共用递归状态和访问上限。可达 X/Z、被采样位越界以及组合反馈环继续保留未解析诊断。

## 定向对照

| 用例 | 策略 208 | 策略 209 |
|---|---|---|
| SystemVerilog 与 VHDL 查表的两种输出值分别选择 A、B | 跳过采样寄存器，零条路径 | 各报告一条到物理切换时钟的跨域 |
| 两个可达地址均选择反相的 A | 时钟未解析 | 识别 A 的下降沿并通过验收 |
| 查表只可选中值为零的表项，其他表项含 X/Z | 时钟未解析 | 固定选择 A，验收通过 |
| 查表输出恒低，禁止接收寄存器写入 | 报告一条跨域 | 证明使能恒低，验收通过 |
| 部分切片只有低位始终有有效数据 | 两种用法均无法解析时钟 | 使用低位时恢复跨域，使用可能补 X 的高位时仍阻断 |
| 可达 X、地址部分越界或下标形成反馈环 | 未解析 | 仍阻断验收 |

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。离线 Release 构建通过全部 999 项 CTest。DMG 通过镜像校验、应用签名和 SHA-256 核验。包内 CLI 与 Cocoa 应用均通过查表选择同域时钟的用例，并拦截查表驱动的跨域时钟切换。两个程序的最低部署目标均为 macOS 15.0。

对照策略 208 复跑 109 个固定工程配置。时钟报告、CDC 路径、严格验收和建议 SDC 均一致，未驱动依赖诊断均为 1,352 条。

SystemVerilog 和 VHDL 工程脚本分别通过 65 项和 49 项检查，原有断言全部通过。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
