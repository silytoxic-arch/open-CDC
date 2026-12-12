# macOS 临时卷构建

本机数据卷空间不足时，链接器无法在 `build/bin` 写出可执行文件，Strict CDC 测试报告和 Qt 打包也需要额外空间。把 `TMPDIR` 放到其他卷后，链接器仍会将最终的可执行文件写入 CMake 指定的输出目录。

`OPENCDC_MACOS_SCRATCH_DIR` 接受 macOS 上一个已存在的可写目录。每个 CMake 构建树在其中使用各自的子目录，存放 CLI、开发版 GUI、测试程序、测试生成文件和 Qt 部署临时文件。构建对象、静态库、CTest 注册和发布的 `local-macos/<配置>/OpenCDC.app` 保存在原构建树。显式设置 `OPENCDC_MACOS_STAGING_ROOT` 时，应用打包使用该环境变量指定的位置。清空 CMake 选项可恢复原有路径。

## 本机验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.10.3，Release 配置，启用编译警告即错误。使用 768 MiB 内存卷，临时目录名称包含空格。

```sh
export LC_ALL=en_US.UTF-8
export TMPDIR="$scratch/tmp"
cmake -S . -B "$build" -DOPENCDC_MACOS_SCRATCH_DIR="$scratch"
cmake --build "$build" --config Release --parallel 2
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
cmake --build "$build" --config Release --target opencdc-macos-app-checked
cmake -S . -B "$build" -DOPENCDC_MACOS_SCRATCH_DIR=
```

首次写入工作树时，数据卷报告空间不足。释放了旧测试目录中 1,929 份可由 `cli.strict_cdc_check` 重新生成的 HTML 报告，约 31.6 MiB。首次完整回归发现六个 XDC 用例将临时目录的绝对路径拼进 Tcl 命令，空格使路径被当成两个参数。用例改用从测试约束文件位置解析的相对路径，其中一个 XDC 文件名也包含空格。

配置时验证了缺失目录会被拒绝。CLI、VHDL 工具、测试执行器和开发版 GUI 均链接到内存卷。选择运行的 10 项测试在 6.37 秒内全部通过，覆盖 XDC 用例、CLI 临时输出、安装检查，以及 CMake 打包目录和环境变量覆盖。全量 CTest 串行通过 1,098 项，用时 76.40 秒。

`opencdc-macos-app-checked` 在内存卷完成 Qt 部署。唯一的原生测试实例保持主窗口可见四秒后正常退出。发布的 arm64 应用通过 `codesign --verify --deep --strict`。验证前后均未发现 OpenCDC 应用进程。清空 CMake 选项后复核了 `bin`、`tests/strict_cdc_check` 和 `tests/install_smoke` 的目录标识，确认原目录仍在原位，生成的测试和打包命令也已恢复默认路径。随后卸载了内存卷。
