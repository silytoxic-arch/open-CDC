# Project Explorer 保留源文件浏览位置

重新分析时，此前会整体重建 Project Explorer，清除所选源文件并重算文件名列宽。现在普通重跑保留项目配置项及其选中状态，单独更新 Modules 和 Included files。保留这两组原有的展开状态，仍存在的同一项可继续选中。源文件清单变化后按新配置显示，旧清单的条目随之清除。

Save Project As 只更新工程树根节点的清单路径，保留当前文件选择和已有分析分组。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 配置启用编译警告即错误。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 5
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --file-list-refresh-test
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --file-list-refresh-test
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
```

- Cocoa 和 offscreen 工程树测试均通过。界面中直接显示配置的 HDL 文件，双击会打开该文件。重复 Run 后，选中源文件、列宽、模块折叠状态及所选包含文件保留。更换嵌套文件列表会替换源文件并移除旧包含分组。Save As 更新清单路径并保留源文件选择和分析分组。
- 全量 CTest 串行通过 1,101 项，用时 69.93 秒。验证前后均无 OpenCDC 进程。
