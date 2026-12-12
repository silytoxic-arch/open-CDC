# macOS 工程字段校验与读取前检查

## 独立反例

工程 parameters.UNSAFE=1 将输出连接到跨域同步链第一拍；UNSAFE=0 使用第二拍。修复前把顶层 parameters 拼成 paramters 会被静默忽略，软件分析默认的两拍配置并严格退出 0；正确拼写时实际分析第一拍旁路，严格退出 5。

永久反例位于 tests/reference/project-fields。基线使用 fbadad4 二进制，其 ProjectConfig.cpp 与上一版 4333487 相同。Icarus Verilog 13.0 对同一 RTL 分别设置两个参数值：19 ns 第一拍已对外可见而正常输出仍为旧值，26 ns 两拍输出更新。该仿真只确认参数控制的采样级数，不验证物理亚稳态或 MTBF。

## 修复

工程根对象只接受格式定义中的字段，sources 对象只接受 file/library，constraints 对象只接受 file/ref。未知字段按 PRJ-SCHEMA 报错，消息包含完整字段上下文和数组索引，位置指向该值在工程 JSON 中所在行列。重复字段、已知选项的类型/范围和原有 options 未知字段拒绝行为保留。

先验证全部源条目的结构以及其他配置字段，再展开任何源文件清单。较后源条目中的未知字段、错误的约束作用域键、无效 minSyncStages、无效参数类型和 includeDirs 类型，都不会先去读取前面的清单。有效配置的源顺序、宏/包含目录合并、库设置、约束作用域和保存回读保留。

Strict CDC 策略为 281，工程与报告格式版本不变。无效配置的普通和严格 CLI 都退出 2；正确的第一拍旁路普通退出 0、严格退出 5；正常两拍配置均退出 0。不会自动纠正、丢弃未知配置或替用户选择参数值。

## 本地结果

macOS 15.3.1 arm64，Apple Clang 17，Qt 6.10.3，最低部署目标 14.0。

- 两项新单元测试共 66 条断言，覆盖根字段、大小写和空字段、源和约束对象、数组索引、未知字段位置、全部有效字段保存回读，并用注入读取器确认无效配置读取次数为零。
- 新 cli.project_fields 以七种配置分别运行普通/严格模式，检查 14 次退出及未知字段诊断。旧 CLI 在 typo 用例返回 0，运行相同验收脚本按预期失败。
- gui.project_file_open 增加未知字段工程打开，确认不读取不存在的 missing.f，直接显示 PRJ-SCHEMA、字段名和行号，并保留活动工程和上一轮结果；之后可恢复打开有效工程。
- 最终完整 CTest 1,136/1,136 通过，用时 51.84 秒。165 项桌面测试全部串行、峰值一个 OpenCDC，结束后无残留。
- 与基线对照 RGMII、MultiBoot、VHDL 异步 FIFO、混合语言高级 CDC，路径数 30、0、4、16，严格退出 5、5、5、3。除策略号 280→281 外，工程、展开、RTL、时钟、CDC、诊断、摘要与验收对象一致；每工程四张 CSV 表逐字节一致。

复现入口：

```sh
cmake --build "$BUILD" --config Release --parallel 6
"$BUILD/bin/opencdc" analyze tests/reference/project-fields/typo.ocdc.json --require-clean
# 退出 2，PRJ-SCHEMA: unknown project field 'paramters'
"$BUILD/bin/opencdc" analyze tests/reference/project-fields/clean.ocdc.json --require-clean
# 退出 0
"$BUILD/bin/opencdc" analyze tests/reference/project-fields/override.ocdc.json --require-clean
# 退出 5，CDC-002
ctest --test-dir "$BUILD" -C Release --parallel 6 --output-on-failure --no-tests=error
```

本轮校验的是工程 JSON 及其依赖展开顺序，不声称验证所有 HDL 参数的工程意图。Desktop 嵌套清单的系统访问阻塞仍有未确认根因的边界。构建使用临时目录副本，源码位置不变；曾误用 Desktop 下的 CMake 脚本路径而阻塞，停止该任务进程后改用临时副本完成验证。未改变系统权限，未推送 GitHub，未构建其他平台。完整日志及基线证据位于发行工作区 project-fields 目录。
