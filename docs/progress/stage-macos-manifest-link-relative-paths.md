# macOS 工程符号链接的相对路径

打开原生工程时，相对源文件、约束和豁免路径以最终清单所在目录为基准。界面仍显示所选的入口。桌面保存先解析实际写入目标，再按该目录生成工程 JSON，并使用既有的清单版本、输入保护和目录锁检查。工程编辑对话框和默认豁免文件位置也使用清单目录。清单快照与记录时的入口绑定，复制配置到新入口后会使用新位置。链接改向后，保存与新增豁免都要求重开工程。

## 复现与回归

基线 `b23ca43` 直接打开临时清单时分析成功。通过另一目录的链接打开同一个清单时，到链接目录查找 `rtl/top.v`，返回 `FE-FILE-NOT-FOUND`。另存链接与清单的目录深度不同时，基线写入的相对路径使直接重开目标后找不到源文件和约束。

旧版经跨目录链接保存的清单可能仍含按链接目录写出的相对路径。当前版本按实际清单目录解释这些路径。

回归覆盖跨目录链接链、已有目标、悬空链接、保存后从两种路径重开、整体移动实际工程目录，以及打开后链接改向时拒绝覆盖。Cocoa 编辑自测通过跨两级目录的链接保存，检查链接身份以及重开后的 HDL 和约束路径。

CLI 对照核对直接打开与链接打开的分析及严格验收。首次添加默认豁免时，豁免文件位于实际清单旁，CLI 在所选入口生成可重开的独立清单。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。路径专项通过 2 个用例共 50 个断言，943 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略版本为 152。

将最终 CLI 与基线对照运行 109 个 SystemVerilog 和 VHDL 工程配置。退出码、诊断、展开、RTL、时钟分析、CDC 数据、Strict CDC 判定及建议约束均一致。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 arm64、应用 ad hoc 签名和 SHA-256 校验。包内 Cocoa 桌面版通过跨目录链接保存与重开，CLI 通过验收、导入和豁免回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
build/bin/opencdc_tests 'macOS opens a linked project*,macOS desktop save serializes*'
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --edit-test ../worktree/examples/smoke/smoke.ocdc.json
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/manifest-link-relative-paths-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/manifest-link-relative-paths-packages"
```
