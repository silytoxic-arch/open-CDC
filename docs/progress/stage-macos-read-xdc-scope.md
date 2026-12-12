# XDC 导入作用域

基线为本地提交 `353f825`，OpenCDC 0.96.1、Strict CDC 策略 51。显式传入空 `-cells` 或空 `-ref` 会使文件按顶层作用域执行。程序也允许不存在的路径、寄存器和端口作为实例作用域。复现工程中，这些入口都执行了文件中的互斥时钟组，隐藏了两条跨域路径并错误通过严格验收。

策略 52 在读取文件前验证显式实例选择，支持文本路径、Vivado 生成块别名和已解析的层级对象。任何无效目标都会使本次导入停止并产生诊断。组合 `-ref` 和 `-cells` 时，子实例路径相对于所选模块的各实例解析。省略作用域时，文件在当前实例中执行。综合的 out-of-context 约束由工具报告为未支持。 [AMD Vivado Tcl 命令参考](https://docs.amd.com/r/en-US/ug835-vivado-tcl-commands/read_xdc) · [AMD Vivado XDC 作用域示例](https://docs.amd.com/r/2022.2-English/ug903-vivado-using-constraints/Setting-XDC-File-Scoping-Properties-Example)

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，917 项 CTest 全部通过。对比旧包与候选构建，八个无效或未支持的作用域案例从验收通过且零路径变为阻断且报告两条未知跨域路径。顶层明确导入仍可通过。单元测试还覆盖组合选择、真实对象集合、重复实例去重、混合无效列表以及当前实例。
- 对比 SystemVerilog 与 VHDL 工程语料的 109 个固定配置，包括使用 `read_xdc -ref` 的 Open Logic。除策略版本号外，时钟、CDC、诊断和严格验收结果均一致，未驱动依赖诊断共 2,857 条。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验，DMG 的 ad hoc 签名和 Cocoa 桌面应用通过验证。两个包内 CLI 对六个案例生成一致报告。Gowin Cam2DVI 默认 60 Hz 整板报告与基线一致，共解析 20 个时钟和 7,006 个寄存器。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/read-xdc-scope-packages"
```
