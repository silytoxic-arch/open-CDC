# macOS 黑盒跳过连接的驱动实例

桌面 **Skipped Connections → Black-box outputs** 与 HTML 黑盒连接表列出已确认的驱动实例和模块名。具备唯一驱动实例的桌面记录可双击驱动列跳转到实例化语句。JSON 在对应的跳过记录中附带 `blackBoxDrivers` 和 `blackBoxDriverEvidenceComplete`。

分析保留原有黑盒源分组，使用连接实际涉及的位追溯实例。独立位分别连接多个实例时，聚合记录列出可确认的多个实例。跨多个实例且无法从合并的位范围确认驱动时，表中显示无法确定。黑盒内部和跨越黑盒边界的路径继续标注为未检查。

## 本机验证

```sh
cmake --build "$build" --config Release --parallel 5
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
"$build/bin/opencdc" analyze "$project" --quiet --require-clean --json "$json" --html "$html"
```

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，Release 构建启用编译警告即错误。桌面回归覆盖拆分总线的单驱动与多驱动寄存器、合并依赖范围无法确认驱动的寄存器、锁存器和带时序约束的输出。CLI 验收核对 JSON 与 HTML 中的实例、模块名和源位置，并确认普通输入记录不带黑盒驱动证据。

用 23 个本地 MultiBoot 源文件复测。86 条黑盒来源的跳过记录均确认了驱动实例，涉及 8 个实例。移除新增的 JSON 证据字段后，CDC 对象与上版一致。严格验收仍以退出码 5 标记覆盖缺口。

全量 CTest 串行通过 1,098 项，用时 65.04 秒。
