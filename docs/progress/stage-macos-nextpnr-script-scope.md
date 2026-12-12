# macOS nextpnr 预打包脚本时钟声明

基线为本地提交 `125586f`。旧版逐行匹配 `ctx.addClock`，因此会应用条件分支里的缩进调用，也会读取文档字符串中看起来像时钟声明的内容。合法的顶层调用只要分成多行，就可能被跳过。

现在按 Python 语句边界静态读取脚本。括号、引号、注释和续行用于确定语句范围。独立的顶层调用使用字面网络名和十进制频率时可以导入，包括多行参数和结尾逗号。字符串与注释中的示例不会生成声明。条件分支、赋值或其他表达式里的调用，以及参数无法静态求值的调用会保留诊断。每条声明和诊断都指向原始脚本的起始行。分析器采用静态导入，无须执行 Python。未能导入的时钟约束会使 Strict CDC 阻止验收，并使建议的生成时钟和异步分组暂缓导出。Strict CDC 策略为 253。

## 原始工程与对照

CSI2Rx 使用固定提交 `582f870d31404f58fffa557459b4c0dbd9b85937`，顶层 `top`，iCEBreaker 的 iCE40 UP5K，原始 RTL、`icecam.pcf` 和 `constraints.py`。复现仅改动本地约束副本。 [源工程](https://github.com/daveshah1/CSI2Rx/tree/582f870d31404f58fffa557459b4c0dbd9b85937/verilog_cores/test/icebreaker) · [MIT 许可证](https://github.com/daveshah1/CSI2Rx/blob/582f870d31404f58fffa557459b4c0dbd9b85937/LICENSE)

| 输入 | 基线 D-PHY 周期 | 修复后 |
|---|---:|---|
| 原始 iCEBreaker 脚本 | 10.4166666667 ns | 同一时钟源、周期和五条 CDC 路径 |
| 原始脚本后加入 `if False` 下的 3 MHz 声明 | 333.333333333 ns | 保留 10.4166666667 ns，在条件调用所在行提示待核验 |
| 文档字符串内加入 3 MHz 示例，顶层 96 MHz 调用改为多行 | 333.333333333 ns | 保留 10.4166666667 ns，从多行调用的起始行记录声明 |

三种修复后输入的发射寄存器、捕获寄存器及各条跨域关系一致，均为五条 CDC 路径，其中两条已同步。末两种输入没有产生重复时钟诊断。

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
build/bin/opencdc_tests '[nextpnr],[constraints],[sdc-suggest],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 198 个用例及 3,859 条断言。

完整 CTest 通过 1,068 项，用时 35.68 秒。只读挂载 DMG 后，包内 CLI 的三组 iCEBreaker 对照、建议 SDC 和 HTML 检查均通过。Cocoa 后台导出、200 时钟 JSON 和 800 时钟矩阵通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `76d9cbae1a0802ea8e3f6ae895805b5249f0f324442765003393d853e5a48bbb`。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板，包含 iCEBreaker 原工程与 iCE40 RISC-V USB 工程。归一化运行时间与策略版本 252 到 253 后，110 项的分析 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。Cam2DVI 整板包含 243 条 CDC 路径。
