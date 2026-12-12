# macOS 受约束地址的物理驱动

以 `00ed4d0` 为基线，将 Strict CDC 更新至策略 210。时钟语义沿 SDC 声明所在的节点核对，地址的二值性和常量则沿 RTL 物理接线核对。查表和动态读写可以由已声明的输入时钟、寄存器输出或组合逻辑提供地址。厂商模型不透明的输出仍是物理追踪的边界，悬空和反馈环继续保留未解析诊断。

常量分析分别保存物理地址和时序路径的推导结果，共用循环检测。这样既能确认跨声明连线的查表结果，也能在同一信号具有不同数据端时钟声明时保留它们的身份。

## 定向对照

| 用例 | 策略 209 | 策略 210 |
|---|---|---|
| 带时钟声明的输入参与查表，可达数据均是 A | 捕获时钟未解析 | 保留 A 并通过验收 |
| SystemVerilog 或 VHDL 通过这种地址切换两个时钟 | 跳过采样寄存器，零条路径 | 各保留一条到切换输出的跨域 |
| 地址的声明位于寄存器别名或组合逻辑结果 | 捕获时钟未解析 | 两种用例均恢复跨域并阻断验收 |
| 悬空或反馈地址带有时钟声明 | 捕获时钟未解析 | 仍阻断验收 |
| 数据端两份时钟声明指向同一物理信号 | 受约束地址未解析 | 数据端时钟身份保持独立，捕获路径仍列为待核验 |
| Quartus 生成时钟源通过查表选择 A 的反相 | 无法核验主时钟和 Tcl 周期条件 | 核验主时钟 A、20 ns 周期和 5 ns 上升沿，验收通过 |

单元用例分别先执行时序值查询与物理地址查询。两个顺序均能证明固定地址，并在时序查询处维持声明边界。

## 本机验证

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。离线 Release 构建通过全部 1,000 项 CTest。DMG 通过镜像校验、应用签名和 SHA-256 核验。包内 CLI 和 Cocoa 应用均通过同域用例，并拦截受约束地址驱动的跨域时钟切换。两个程序的最低部署目标均为 macOS 15.0。

对照策略 209 复跑 109 个固定工程配置。时钟报告、CDC 路径、严格验收和建议 SDC 均一致，未驱动依赖诊断均为 1,352 条。

SystemVerilog 和 VHDL 工程脚本分别通过 65 项和 49 项检查，原有断言全部通过。

```sh
build_dir=../macos-local/build
corpus_root=../..
export LC_ALL=en_US.UTF-8 GIT_ALLOW_PROTOCOL=file
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/ci/sv-corpus.sh "$build_dir/bin" "$corpus_root/corpus-sv"
bash tools/ci/vhdl-corpus.sh "$build_dir/bin" "$corpus_root/corpus-vhdl"
```
