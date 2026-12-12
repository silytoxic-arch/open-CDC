# macOS 前端提前退出时的 HDL 输入保护

前端把已经读取的 HDL 和 IP 文件记录到本次分析。Verilog 编码预读和 slang 解析共用这份记录，涵盖通过宏指定的头文件。VHDL 按读取顺序记录源文件，混合语言展开也使用同一份记录。前端提前失败、回退或重新解析后，报告导出仍可核对这些路径。

## 复现与回归

基线 `2cffb69` 在正常源文件里读完 `included-export.vh` 后，因第二份 Verilog 源文件无读取权限返回 `FE-FILE-READ`。同一命令仍把 JSON 写进头文件，并生成了另一个 HTML 报告。CLI 回归检查覆盖冲突退出码、头文件 SHA-256，以及同批 HTML 路径。VHDL 单元回归在下一份源文件缺失时检查已读取路径。

候选版拒绝直接目标、符号链接和硬链接，保留头文件字节、链接和同批输出的状态。独立路径依然能保存 JSON 和 HTML，JSON 保留原本的前端错误和 Strict CDC 失败判定。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。938 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

对照基线运行 109 个 SystemVerilog 和 VHDL 工程配置。退出码、诊断、展开、RTL、时钟分析、CDC、Strict CDC 判定和建议约束均一致。

只读挂载 DMG 并完整解包 TGZ。两种产物均通过 arm64、应用 ad hoc 签名及 SHA-256 校验。包内 CLI 通过验收、工程导入、豁免和报告覆盖保护回归，Cocoa 桌面端通过验收、工程编辑和启动自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
build/bin/opencdc_tests 'VHDL frontend retains source reads after a later file fails'
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/report-hdl-inputs-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/report-hdl-inputs-packages"
```
