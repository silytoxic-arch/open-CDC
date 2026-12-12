# 约束文件加载链

基线为本地提交 `944acb8`，OpenCDC 0.96.1、Strict CDC 策略 52。旧版仅计数 `source` 的嵌套层数。交替执行 `read_xdc` 和 `source` 可以执行第 18 层文件，且无诊断。直接循环的 `read_xdc` 缺少终止条件。

策略 53 为两条命令共享当前加载链。规范路径识别 `./`、`../` 等写法指向的同一个文件。顶层文件可再嵌套 16 层。重复进入正在执行的文件或超过上限时，报告错误所在处与加载链，跳过这次导入并继续处理后续约束。文件结束后可再次导入。过程定义所在的文件仍用于解析相对路径和定位诊断。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，918 项 CTest 全部通过。直接循环、混合命令间接循环和两个命令交替的深度案例均能报告出错行及加载链。第 16 层正常执行，第 17 层停止进入。发生错误时仍会分析后续约束。另验证了顺序重复加载、过程内重新加载及 macOS 符号链接别名。
- 对比 SystemVerilog 与 VHDL 工程语料的 109 个固定配置。除策略版本号外，时钟、CDC、诊断和严格验收结果均一致，未驱动依赖诊断共 2,857 条。
- arm64 DMG 和 tar.gz 均通过 SHA-256 校验，DMG 通过 ad hoc 签名和 Cocoa 测试。两个包内 CLI 对三个回归案例生成相同报告，桌面应用对循环案例阻断验收。Gowin Cam2DVI 默认 60 Hz 整板报告与基线一致，共解析 20 个时钟和 7,006 个寄存器。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/constraint-includes-packages"
```
