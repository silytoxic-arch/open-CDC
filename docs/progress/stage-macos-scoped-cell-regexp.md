# 局部单元正则与严格验收

基线为本地提交 `9ba65ba`，OpenCDC 0.96.1、Strict CDC 策略 50。进入实例 `u_local` 后，`get_cells -regexp {local_stage_reg|victim_reg}` 把正则拼接成 `u_local/local_stage_reg|victim_reg`。第二个分支命中顶层寄存器 `victim`，使局部假路径约束同时覆盖两条跨域连接，严格验收错误通过。带 `^` 的局部表达式也因前缀拼接而无法匹配。

策略 51 先按当前实例的完整路径限定候选单元，再将用户的正则与实例下的相对名称匹配。返回的对象保留完整名称和原有标识。子实例、逐位寄存器名称和不区分大小写等查询沿用原有匹配逻辑。`read_xdc -cells` 使用的 Vivado 生成块别名可在唯一匹配时解析为实例的完整路径。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，916 项 CTest 全部通过。局部交替表达式、锚点和 `read_xdc -ref` 只给实例内路径应用例外，顶层路径的未知关系阻断验收。顶层显式选择两条路径仍可通过。另有测试覆盖嵌套实例、大小写及 `read_xdc -cells` 生成块别名。
- 用上一个安装包和最终构建运行 SystemVerilog 与 VHDL 工程语料的 109 个固定配置。除策略版本号外，时钟、CDC、诊断和严格验收结果均一致，未驱动依赖诊断共 2,857 条。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。DMG 通过 ad hoc 签名和原生 Cocoa 测试，两个包内 CLI 对四个回归案例生成一致的报告。Gowin Cam2DVI 默认 60 Hz 整板报告与基线一致，共解析 20 个时钟和 7,006 个寄存器。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/scoped-cell-regexp-packages"
```
