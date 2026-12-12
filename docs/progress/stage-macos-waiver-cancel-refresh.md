# macOS 豁免变更后的取消与重跑

基线 `0c39a61` 添加豁免并取消自动重跑后，仍允许导出变更前的 HTML 报告。桌面端现在会在成功添加、编辑或删除豁免后清除旧的分析视图与 Strict CDC 判定，再按保存后的配置运行分析。取消后，文件仍保留已保存的变更。普通重跑取消时继续保留上次完整结果。

## 复现与回归

Cocoa 自测在每次成功变更后取消自动分析，核对结果视图、Strict CDC 状态及 HTML、CSV、建议 SDC 和示意图导出。随后手动重跑，核对规则命中、豁免理由及删除结果。冲突导致的保存失败保留当前结果；普通取消测试核对上次完整结果可继续查看。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。两项定向 Cocoa 自测通过。全部 945 项本机 CTest 通过，其中包括普通取消、规则命中豁免、输出豁免和按时序例外豁免。

软件版本为 0.96.1，Strict CDC 策略版本为 152。构建的 CLI 与上阶段通过 109 个工程配置对照的 CLI 逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两个包的 ARM64 架构、应用 ad hoc 签名及 SHA-256 校验通过。从两个包运行 Cocoa 应用，均通过豁免变更后的取消与重跑回归。包内 CLI 通过工程导入、严格验收和豁免恢复测试。


```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --cancel-test ../worktree/examples/smoke/smoke.ocdc.json
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --waive-test ../worktree/examples/cdc_advanced/cdc_advanced_waived.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/waiver-cancel-refresh-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/waiver-cancel-refresh-packages"
```
