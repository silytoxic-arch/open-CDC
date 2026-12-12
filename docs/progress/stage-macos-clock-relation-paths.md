# 从时钟关系查看 CDC 路径

基线为 `69338d0`。在 Relations 选中单元格后，按钮显示该发起端和接收端的 CDC 路径数量。打开后，路径表与原理图使用已有的路径选择流程。清除时钟对过滤可返回此前的手动过滤。

矩阵入口按发起时钟与接收时钟的标识过滤。上升沿、下降沿及同一时钟对内不同的路径判定都保留在路径表中。没有发起时钟的异步复位输入归入已有的复位覆盖。报告表格的原有入口继续按显示边沿与路径关系筛选。

重新分析同一个工程时，仅在两侧时钟的名称、来源和类型分别唯一匹配时恢复矩阵的路径范围。切换工程、清空结果及无法确定时钟身份时会撤销该范围。

## 定向验证

混合判定用例产生两条 A → b 跨域路径，其中一条为异步，另一条的关系未知。矩阵按钮打开两条路径，反向单元格显示零条。报告的分类链接各打开一条路径。另核对重跑、返回手动过滤、无发起域的复位、双边沿及同名时钟身份。

## 本机构建

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。本地二进制声明最低 macOS 15.0。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-pair-review-test build/tests/strict_cdc_check/endpoint_evidence_split_mixed.ocdc.json
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,092 项。挂载安装包后在原生 Cocoa 界面复测混合判定用例、矩阵路径跳转、重新分析与恢复筛选。Colorlight 的 JSON 在去除运行时间字段后与上一阶段逐项一致，严格验收返回 5。

本地安装包 `OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `9c4c1a5e8972c5d23aa2b05799ec55699c87860292a517f28c62ef93908dbc31`。
