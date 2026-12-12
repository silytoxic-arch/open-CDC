# 校验复合时序例外的完整豁免范围

基线为本地提交 `963eee7`，OpenCDC 0.96.1、Strict CDC 策略 96。复现工程分别用两份约束文件限定 setup 和 hold。基线把路径的两条依据拼成一个字符串，单独匹配 setup 文件的豁免就会命中。这使四位数据路径和两寄存器异步复位组的严格验收均返回 0。

策略 97 记录两个条款各自的边界。按例外选择时，单个通配式须逐条匹配，显式的成对选择器也须分别匹配对应条款。桌面创建豁免时为两条约束生成文件名和行号模式。HTML 概览、桌面列表和豁免预览显示各自的检查类型和文件位置。路径的 JSON、CSV 字段沿用原格式。

## 本地 macOS 验证

- 四位数据路径的单侧豁免命中数为 0，严格验收返回 3 并报告未豁免违规。两寄存器复位组的单侧豁免命中数为 0，严格验收返回 5 并保留复位风险。完整成对选择器在两种用例均命中一次，严格验收返回 0。
- 回归覆盖了只匹配 setup、只匹配 hold、显式匹配两条和同一通配式逐条匹配的情形。含 ` and ` 的文件名正确显示。单元测试替换 hold 文件名时，原成对选择器留下待审查的路径。
- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，926 项 CTest 全部通过。
- 固定 SystemVerilog 和 VHDL 语料的 109 个工程配置完成对比。诊断、时钟模型、CDC 结果、严格验收判定及建议 SDC 与基线一致。语料对比通过本地管道读取 JSON，以减少临时磁盘占用。
- Cocoa GUI 回归在两个工程副本中创建、编辑和移除路径豁免，再分别通过双条款选择器应用 CDC-003 和 CDC-006 豁免。
- DMG 和 tar.gz 内的 CLI 与本机构建逐字节一致。挂载镜像后验证四种正反例的 CLI、HTML 和 Cocoa GUI。应用使用本地 ad hoc 签名，两个包均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/scoped-waiver-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/scoped-waiver-packages"
```
