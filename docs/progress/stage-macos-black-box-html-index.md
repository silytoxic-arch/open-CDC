# macOS HTML 报告的黑盒实例索引

导出的 HTML 报告在 **Unknown module coverage** 的边界表中提供实例级复核链接。实例索引列出有驱动证据的存储连接与带时序约束的输出。点击目的端可跳到原表并高亮该行。原表中的驱动实例名称可返回索引。多个黑盒分别驱动同一条聚合记录时，各实例的清单链接到同一行。

链接使用分析内部的实例身份和表内行号。存储连接和带约束输出各保留原有的 500 行 HTML 明细上限。超出上限的记录仍计入已归因数量，页面只链接到实际显示的行。归因不明的记录仍可在黑盒明细表查看。完整记录可在桌面界面和 JSON 中查询。

## 本机验证

```sh
cmake --build "$build" --config Release --parallel 5
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error -R '^unit\.HTML links black-box'
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
"$build/bin/opencdc" analyze "$project" --quiet --require-clean --json "$json" --html "$html"
```

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3。定向测试通过，覆盖共享驱动、转义实例名、无法归因的组合依赖、无连接实例、带时序约束的输出和 HTML 上限。全量串行 CTest 通过 1,099 项，用时 72.37 秒。

用 23 个本地 MultiBoot 源文件复测，生成 8 个可复核实例和 86 条连接链接。新增锚点唯一且链接目标均存在。本机 WebKit 验证了边界至实例索引、连接跳转和高亮、以及从连接返回实例的完整操作。HTML 从 185,244 字节增至 208,583 字节。CDC JSON 对象与上版一致，严格验收退出码为 5。

本地 arm64 应用通过严格签名校验。原生启动验证运行一次，窗口持续可见四秒后正常退出，结束时 OpenCDC 进程数为 0。
