# macOS 工程编辑器直接显示源文件名

空的新建工程先按表头计算文件列宽，之后添加的长路径容易显示成 `/…`。Sources 页面现在将文件名、VHDL 库和目录分列。文件列有可读的初始宽度，并随着较长的文件名扩展。新增文件后滚动到首个新条目。文件名和目录的提示显示完整路径。

文件路径继续参与去重、顺序调整和保存。来自不同目录的同名文件可以同时添加，并用目录列区分。VHDL 库仍可独立编辑。

## 本机验证

```sh
cmake --build "$build" --config Release --parallel 3
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error \
  -R '^gui\.(project_edit(_gowin|_quartus)?|project_save_dialog)$'
QT_QPA_PLATFORM=offscreen "$gui" --edit-test "$project" --screenshot "$preview"
ctest --test-dir "$build" -C Release --parallel 1 --output-on-failure --no-tests=error
```

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，Release 配置启用编译警告即错误。定向 CTest 串行通过 5 项，用时 2.63 秒。测试覆盖空列表追加、长文件名、不同目录的同名文件、去重、VHDL 库编辑、重新排序以及保存重开。使用相同的 23 个本地源文件重建临时工程，实测预览显示文件名和完整目录，保存重开测试通过。

全量 CTest 串行通过 1,098 项，用时 103.48 秒，包含安装包烟雾测试。原本地应用路径已更新为签名的 arm64 构建，并通过严格签名校验。打包前后的进程清单一致，用户正在运行的窗口保持打开。
