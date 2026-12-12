# macOS 黑盒组合依赖的驱动归因

当跳过连接的源位范围横跨多个黑盒时，OpenCDC 复用有上限的端点追踪，核对存储输入、锁存器输入和带时序约束的输出实际使用了哪些源位。读取同一范围的不同目的位仍分别核对，避免漏掉只影响其中一位的驱动实例。普通源位和未读取的总线间隔不计入黑盒归因。

同一实例覆盖整个源位范围时沿用快速检查。端点追踪超出 8,192 个输入工作量上限或无法核对依赖范围时，保留证据不完整标记。改进后的证据供桌面实例筛选、HTML 索引和 JSON 使用。

## 本机验证

```sh
cmake --build "$build" --config Release --parallel 5
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error \
  -R '^unit\.HTML links black-box|^gui\.output_coverage$'
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
"$build/bin/opencdc" analyze "$project" --quiet --require-clean --json "$json" --html "$html"
```

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3。定向 CTest 通过 3 项，用时 22.09 秒，覆盖跳读中间位的归约逻辑、多个目的位同一源位范围但实际读集合不同、混合驱动锁存器和带约束输出、以及超过追踪上限的归约逻辑。全量串行 CTest 通过 1,099 项，用时 65.06 秒。

与本地安装包 `8dc7909` 的 CLI 对照同一个缩减工程。`top.q_expr` 从无法归因变为确认 2 个驱动，`top.q_group` 从无法归因变为确认 3 个驱动，8,193 位的 `top.q_wide` 仍标为证据不完整。其余 CDC 字段一致，两版严格验收均返回 5。

用 23 个本地 MultiBoot 源文件复测。CDC 对象与上版一致，HTML 保留 8 个实例组和 86 条连接链接，严格验收退出码为 5。

本地 arm64 应用通过严格签名校验。原生启动验证运行一次，窗口持续可见四秒后正常退出，结束时 OpenCDC 进程数为 0。
