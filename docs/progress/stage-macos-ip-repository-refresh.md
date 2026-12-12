# macOS 重复分析时刷新 Vivado IP 仓库

在同一桌面进程中修改或移动 Vivado 自定义 IP 后，重新运行分析即可使用更新后的组件。每次分析首次查找仓库 IP 时建立自己的索引，本次分析的各个 IP 和自动顶层探测复用该索引。组件匹配依旧使用 vendor、library、name 和 version。报告导出继续保护这次查找实际读取的组件描述文件。

## 复现与回归

回归在同一测试进程中使用同一个工程配置反复运行分析。先以不匹配的组件版本确认诊断，再改成匹配版本，同时保留 `component.xml` 的大小和修改时间。随后移动整个组件包，再把它移出仓库。用例检查建模诊断及报告保护路径，确认描述移出后重新出现不支持诊断。

基线在版本修正和移动后的检查中有 5 个断言失败。新构建通过仓库相关的 2 个用例，共 44 个断言。

## 本地 macOS 构建与验证

在 macOS 15.3.1 arm64 上使用 Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 生成 Release 构建，启用警告即错误。937 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略版本为 152。

对照基线 `788ec43` 运行 109 个 SystemVerilog 和 VHDL 工程配置。退出码、诊断、展开、RTL、时钟分析、CDC、Strict CDC 判定和建议约束均一致。

只读挂载 DMG 并完整解包 TGZ。两种产物均通过 arm64、应用 ad hoc 签名及 SHA-256 校验。包内 CLI 通过验收、工程导入、豁免和报告覆盖保护回归。Cocoa 桌面端通过验收、豁免、工程编辑和启动自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
build/bin/opencdc_tests '[iprepo]'
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/ip-repository-refresh-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/ip-repository-refresh-packages"
```
