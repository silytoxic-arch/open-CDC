# Tcl 文本和列表中的待解析周期

基线为本地提交 `d0d6f28`，OpenCDC 0.96.1、Strict CDC 策略 46。三个最小用例分别将待解析的 `PERIOD` 放入列表、拼入字符串和用于 `incr`。读取结果后，基线在这三个用例中都执行了互斥组分支，省略了 A 到 B 的跨域路径，严格验收通过。

策略 47 通过字符串位置保留待解析周期，列表相关操作只把该状态传给包含对应值的元素。嵌套列表、`foreach`、过程的可变实参和命令替换继续传递该状态。已知元素和普通计数仍可用。依赖待解析周期的索引、计数操作、正则匹配或动态脚本会产生诊断。整数索引和计数运算在使用前检查范围。

三个最小用例及新增的正则匹配用例均保留一条时钟关系未知的 A 到 B 路径，并阻断严格验收。使用命名时钟读取已知周期仍可应用预期约束。待解析周期通过列表传给数值延时后，端点继续参与分析。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。Release 启用警告即错误，911/911 项 CTest 通过。
- 最终构建对比了 109 个固定版本的真实工程配置。所比对的分析字段及 Strict CDC 判定一致，无驱动诊断均为 2,857 条。
- arm64 DMG 和 tar.gz 通过 SHA-256 校验。DMG 的 ad hoc 签名及原生 Cocoa GUI 通过验证。两个包内 CLI 对五个回归配置的报告和退出码一致。Cam2DVI 默认 60 Hz 整板报告与基线一致，仍解析 20 个时钟和 7,006 个寄存器。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/tcl-deferred-value-final-packages"
```
