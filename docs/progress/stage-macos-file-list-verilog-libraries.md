# macOS 读取 `.f` 中的 Verilog 库文件

`.f` 的 `-v` 路径现在作为独立的 Verilog 编译单元加载。工程可实例化库文件中的模块，也可显式指定库模块为顶层。自动顶层选择保留设计源码中的根。直接列出的源码与 `-v` 引用同一文件时，采用直接源码条目。工程浏览器显示库文件，保存和导出防止覆盖这些输入。

Strict CDC 策略 269 将有效的 `-v` 文件交给前端。缺失文件会报告读入错误。目录检索等未求值选项继续进入 `ignored-file-list-options`。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 配置启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --file-list-refresh-test
```

- 复现工程的 `-v` 文件含已实例化的接收模块和另一个未用单元。上一安装包把接收模块当成黑盒，报告 0 条跨域路径。新版加载库、自动采用 SystemVerilog 2017，检出一条 `TX` → `RX` 跨域路径，顶层仍为 `top`。
- 7 项定向回归通过，覆盖直接源码的优先级、VHDL 顶层实例化 Verilog 库模块、桌面文件列表及导出目标保护。
- MultiBoot 的工程、展开、时钟、诊断、CDC、RTL 及验收阻断项与前一包一致。验收策略版本由 268 更新为 269。
- 全量回归通过 1,111 项，用时 44.21 秒。161 项桌面用例逐个执行，进程采样峰值为 1，退出后无残留进程。CLI 验证库模块可显式选为顶层，缺失库文件保留前端读入错误并阻断严格验收。
