# macOS 工程保存和重新打开

基线 `7f4b628` 已为 `.ocdc` 注册 Finder 工程类型。新建和厂商工程首次另存时，保存对话框仍建议使用 `.ocdc.json`。新增回归从文件菜单触发新建工程并输入无后缀的名称，在旧行为下失败。

macOS 的新建和另存共用同一套保存对话框设置。新建或首次保存没有 OpenCDC 工程文件的配置时建议使用 `.ocdc`。另存已有工程时读取原目录和文件名作为建议。输入无后缀的名称时补上 `.ocdc`，明确输入的 `.ocdc.json` 会原样交给现有保存逻辑。普通编辑继续写入当前工程文件。Qt 的 Cocoa 实现会使用第一项匹配后缀处理原生保存面板中未填写后缀的文件名。 [Qt 6.10.3 Cocoa 保存面板实现](https://github.com/qt/qtbase/blob/v6.10.3/src/plugins/platforms/cocoa/qcocoafiledialoghelper.mm)

两个扩展名继续使用同一种 JSON 格式和现有的路径解析及安全写入流程。离屏回归通过文件菜单新建并分析工程，再另存旧后缀副本和中文名称副本。向应用投递文件打开事件后，检查保存后的工程能重新分析，并解析到原始 HDL、约束及头文件目录。另用仓库的 Vivado 示例检查厂商工程首次另存。

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
export LC_ALL=en_US.UTF-8
cmake --build build --config Release --target opencdc-gui --parallel 3
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.(project_save_dialog|project_file_open|project_drop|background_reload|background_export|recent_projects)$'
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_CHECK_COLD_PROJECT="$cold" OPENCDC_MACOS_CHECK_WARM_PROJECT="$warm" \
  OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

针对性检查 7 项全部通过，用时 2.31 秒。全量串行 CTest 共 1097 项，全部通过，用时 77.93 秒。保存对话框以 Qt 离屏模式验证。原生检查使用系统临时目录的两份工程，同一进程先冷启动并分析中文名 `.ocdc`，再接收并分析中文名 `.ocdc.json`。主窗口连续可见四秒，测试实例正常退出。签名校验通过，更新后的本地应用为 arm64，检查后无残留 OpenCDC 进程。
