# macOS 桌面豁免编辑的冲突保护

基线 `0628d32` 在分析后打开豁免编辑器。另一进程修改同编号条目的理由后，旧编辑器仍可覆盖外部修改。删除流程也按旧编号定位条目。

分析结果记录每条有效豁免的已解析 JSON 对象和实际文件。桌面编辑器及删除确认保留用户选中时的记录。写入前核对条目及实际文件，发现冲突后提示重新分析。其他条目的更改会保留，格式化后的同一条目仍可编辑。macOS 原子替换同时核对本次读到的文件字节，防止编辑与发布之间发生的外部写入被覆盖。

## 复现与回归

Cocoa 自测模拟另一进程修改豁免理由，核对编辑和删除均被拒绝、文件内容保留，且无新的分析启动。随后插入另一条豁免，核对原条目的编辑及删除正常完成，且另一条豁免仍在。引擎回归覆盖辅助字段修改、排版和字段顺序，以及符号链接改向内容相同的另一文件。

本机故障注入在编辑已读入 JSON 后、原子写入检查开始时替换豁免文件。基线的 CLI 删除成功并丢弃外部变更。本次构建返回 2，并完整保留外部写入的内容。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。24 项豁免定向用例和全部 945 项本机 CTest 均通过。应用版本为 0.96.1，Strict CDC 策略版本为 152。

对照分析 109 个 SystemVerilog 和 VHDL 工程配置。退出码、诊断、展开、RTL、时钟分析、CDC 数据、严格验收判定和建议 SDC 均与基线一致。

只读挂载 DMG，并完整解包 TGZ。两个包均通过 ARM64 架构、应用 ad hoc 签名和 SHA-256 校验。包内 Cocoa 应用通过编辑冲突回归、启动与工程编辑自测。CLI 通过工程导入、Strict CDC 和豁免恢复测试。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 build/bin/opencdc_tests '[waiver]'
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --waive-test ../worktree/examples/cdc_advanced/cdc_advanced_waived.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/stale-waiver-edits-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/stale-waiver-edits-packages"
```
