# OpenCDC 0.96.1 macOS 本地安装包

2026-12-10 从 `4143fb3` 打包 `OpenCDC-0.96.1-macos-arm64-4143fb3.dmg`，包含桌面应用、CLI 和示例。应用与 CLI 均为 arm64，桌面应用最低部署目标为 macOS 14.0。本次在 macOS 15.3.1 上验证，使用 Apple Clang 17.0.0、CMake 和 CPack 4.0.2、Qt 6.10.3。应用采用本地临时签名，本次只交付本机安装镜像。

```sh
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
cpack --config "$build/CPackConfig.cmake" -C Release -G DragNDrop -B "$package_dir" \
  -D CPACK_PACKAGE_FILE_NAME=OpenCDC-0.96.1-macos-arm64-4143fb3 \
  -D CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY=OFF
hdiutil verify "$dmg"
hdiutil attach -readonly -nobrowse -mountpoint "$mount" "$dmg"
codesign --verify --deep --strict "$mount/OpenCDC.app"
"$mount/bin/opencdc" analyze "$mount/share/opencdc/examples/smoke/smoke.ocdc.json" --quiet
"$mount/bin/opencdc" analyze "$strict_fixtures/clean.ocdc.json" --require-clean --quiet
"$mount/bin/opencdc" analyze "$multiboot_project" --require-clean --quiet --json "$json" --html "$html"
QT_QPA_PLATFORM=cocoa "$mount/OpenCDC.app/Contents/MacOS/OpenCDC" --output-coverage-test "$strict_fixtures"
bash tools/macos/check-app-launch.sh "$mount/OpenCDC.app"
```

- Release 全量 CTest 通过 1,100 项，用时 66.62 秒。
- 镜像校验、只读挂载和严格签名校验均通过。镜像内的 CLI 在随包示例中识别两个时钟和七条跨域路径，干净样例通过严格 CDC 验收。
- 用本地 MultiBoot 工程验证镜像内的 CLI。JSON 的 CDC、时钟、RTL、诊断和严格验收结果与构建前基准一致。HTML 中 8 组黑盒实例的 86 条跳过连接可定位到唯一的明细记录。严格 CDC 以退出码 5 标记覆盖缺口。
- 镜像内的 Cocoa 自检验证了输出覆盖、按时钟族查阅黑盒跳过项以及源代码导航。随后单独通过 Launch Services 启动，确认窗口持续可见四秒，应用正常退出。两项测试依次执行，结束后进程数为 0。

镜像为 31,828,235 字节，SHA-256 为 `4f08a1ec79ea543abcc9e5943cbd88f7cdd88f11b97ece61a8917f7bb83c02da`。
