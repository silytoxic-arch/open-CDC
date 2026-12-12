# 校验项目内豁免编号的唯一性

基线为本地提交 `63ed3a9`，OpenCDC 0.96.1，Strict CDC 策略 97。最小复现包含两条四位 CDC 路径和两份豁免文件。`W-1` 在两份文件中定义，`W-2` 在项目内唯一。基线在严格验收中报告重复编号，但按文件顺序应用第一条定义。一种顺序把两条路径都标为已豁免，反向顺序保留一条违规。

策略 98 按项目检查编号。即使某条定义还存在其他格式错误，相同编号的全部定义也退出匹配。每条冲突诊断定位到当前条目，并注明另一条定义的文件及行号。有效且编号唯一的条目按原始文件顺序应用。指向同一规范路径的引用只读一次，写入时保留现有符号链接。通过 CLI 按编号删除时，若找到多条定义，则列出其位置并保留文件。

## 本地 macOS 验证

- 两种文件顺序、同文件重复编号和带无效字段的重复定义，均保留 `W-1` 原本覆盖的违规。`W-2` 仍命中一次。严格验收返回 1，JSON 与 HTML 显示两处冲突。
- 两份文件各自使用唯一编号时，两条路径均获豁免，严格验收返回 0。通过符号链接与目标路径重复引用同一文件时，严格验收同样返回 0。
- 单元测试覆盖 JSON 转义编号、错误条目的编号占用和文件别名。CLI 回归覆盖重复路径、两个文件顺序、豁免审计及删除冲突编号时保持文件校验值。
- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，928 项 CTest 全部通过。
- 固定 SystemVerilog 和 VHDL 语料的 109 个工程配置完成对比。诊断、时钟模型、CDC 结果、严格验收判定及建议 SDC 与策略 97 基线一致。
- DMG 只读挂载后验证六个正反例的 CLI、HTML 和原生 Cocoa GUI。DMG 和 tar.gz 包含 arm64 桌面应用与 CLI，校验通过，应用采用本地 ad hoc 签名。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/project-waiver-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/project-waiver-packages"
```
