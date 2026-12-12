# macOS 时钟域拓扑

基线为 `18c60e1`。Clock Domains 的 Clock Tree 按主时钟展示各个时钟族，默认打开时钟最多的一族。卡片显示已核验的周期和频率以及模型报告的寄存器数。双击卡片定位原有的寄存器分组。每个时钟族可缩放、拖动和导出为 SVG，导出遵循与其他报告相同的工程输入保护。

连线表示模型记录的来源。虚线和琥珀色卡片标记待核验的时序，包括由上游冲突继承的分支。遇到循环依赖时，循环内的时钟分别保留为待核验的起点。虚拟时钟可单独查看。跨域时序方向和约束依据继续在 Relations 中核对。

## 实际工程与回归

使用 GPL-3.0 的 `bbawj/fpga-web` 提交 `ed4bd598986f767e80843a0399f815a6d265e94e`，目标为 Colorlight ECP5-25K、CABGA256、速度等级 7，顶层为 `top`。整板结果包含 7 个时钟及 3 个时钟族。25 MHz 晶振所在的时钟族包含 5 个时钟。图中 `sysclk` 为 125 MHz、8 ns，关联 374 个寄存器。与策略 267 的旧报告比较，除了运行时间字段，JSON 内容逐项一致，Strict CDC 仍返回 5。 [Colorlight 工程](https://github.com/bbawj/fpga-web/tree/ed4bd598986f767e80843a0399f815a6d265e94e)

定向用例核对物理主时钟、同周期虚拟时钟、派生链、循环、时序冲突和继承的不确定性。测试还核对双击定位、切换时钟族、清空结果、分析期间禁用导出和工程文件保护。800 时钟的关系矩阵用例继续通过。

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3、arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。本地二进制声明最低 macOS 15.0。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
env QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test --screenshot colorlight.png colorlight.ocdc.json
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

完整 CTest 通过 1,091 项。挂载最终 DMG 后核对 arm64、签名及 Qt 运行时，并用包内 Cocoa 界面重新分析 Colorlight。去除生成器原语文件的临时目录前缀后，包内导出的 SVG 与本机无屏幕测试导出的 SVG 逐字节一致。

安装包 `OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `9f231385bfc9b650cdc03bbe345dafbf70810cca545ec6c8d5d1bf43988f14cc`。
