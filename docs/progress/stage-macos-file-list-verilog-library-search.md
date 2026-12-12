# macOS 的 Verilog 库目录搜索

`.f` 的 `-y` 从所在文件列表的目录解析路径。前端按目录声明顺序和 `+libext+` 后缀顺序查找被引用的 Verilog 定义，缺省后缀依次是 `.v`、`.sv`。找到的文件进入单独的库编译单元，继续解析其依赖。显式指定的 Verilog 顶层也可从库目录加载。由 VHDL 组件直接引用的 Verilog 定义可通过 `-v` 或普通源文件提供。

Strict CDC 策略 270 处理这两类选项。库目录不可用时，分析保留已解析设计的结果，同时以警告阻断严格验收。项目浏览器直接展开实际加载的库文件，双击可查看源码。导出检查保护这些文件，JSON 展开结果通过 `searchedVerilogLibraryFiles` 记录它们。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3。Release 构建的最低系统版本为 macOS 14.0。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
```

- 用包含同名候选和未引用文件的双目录工程复现。旧版把接收模块当作黑盒，报告 0 条跨域路径。新版挑选首个匹配文件，检出 1 条 `TX` → `RX` 违规，根实例仍为 `top`。其他候选中的无效 HDL 未影响分析。
- 验证间接依赖、默认 `.sv` 后缀、显式库顶层、缺失目录、保存后重新读取配置，以及桌面直接打开和保护库源码。
- 本机 MultiBoot 工程的展开、时钟、CDC、RTL、诊断和严格验收阻断与上一构建一致。验收策略从 269 更新为 270，JSON 增加了实际搜索结果列表。
- 全量回归共 1,113 项，全部通过，用时 46.42 秒。串行完成 161 项桌面测试，进程峰值为 1，结束后无残留测试进程。
