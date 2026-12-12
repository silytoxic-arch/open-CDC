# macOS 磁盘镜像默认布局

普通 CPack 命令生成的 DMG 在根目录并排显示 `OpenCDC.app` 和 `Applications` 快捷方式。CLI 和示例分别放在根目录的 `bin` 与 `share`。TGZ 仍将安装内容放在带版本号的顶层目录。打包配置按生成器应用布局。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3、CPack 4.0.2，Release 配置。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
COPYFILE_DISABLE=1 cpack --config build/CPackConfig.cmake -C Release -B <output-dir>
```

- `package.macos_layout` 检查生成的 CPack 配置。用修复前的配置执行时检出了缺失的布局设置，重新配置后通过。测试同时检查 DragNDrop 与 TGZ 的设置。
- 完整 CTest 串行通过 1,103 项，用时 68.03 秒。测试前后均无 OpenCDC 进程。
- 一次 CPack 调用生成 DMG 和 TGZ，未传入布局覆盖参数。检查 DMG 布局中的应用和安装快捷方式，并逐项核对 TGZ 中应用、CLI 和示例文件的路径。
