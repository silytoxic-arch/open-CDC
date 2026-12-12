# macOS 从 Finder 打开工程

基线 `c33f145` 支持在窗口中打开或拖入项目。系统文件打开事件在应用层未被接收，离屏回归用例复现了这一情况。

应用在主窗口就绪前暂存系统文件打开请求，随后通过现有后台加载和分析流程处理。已有分析、项目加载、报告导出或模态对话框时保留最近的待打开项目，空闲后处理。关闭窗口会清除待处理请求。项目路径交给现有加载器，由加载器保留项目入口和解析后的目标路径。

macOS 应用包为 `.ocdc` 声明了专用项目类型。新扩展名与现有 `.ocdc.json` 使用同一种 JSON 项目格式。已有文件可继续从应用打开或拖入。系统类型声明以 `.ocdc` 为扩展名。 [Qt 文件打开事件](https://doc.qt.io/qt-6/qfileopenevent.html) · [Apple 文件类型声明](https://developer.apple.com/documentation/uniformtypeidentifiers/defining-file-and-data-types-for-your-app)

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
export LC_ALL=en_US.UTF-8
cmake --build build --config Release --target opencdc-gui --parallel 3
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.(project_file_open|project_drop|background_reload|background_export|close_analysis|recent_projects)$'
ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_CHECK_COLD_PROJECT="$cold" OPENCDC_MACOS_CHECK_WARM_PROJECT="$warm" \
  OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

离屏回归覆盖窗口就绪前的文件打开、后台任务期间请求、模态对话框、工程入口的符号链接以及两个排队请求取最新一个。原生检查使用两个独立工程文件，通过 Launch Services 冷启动并在同一实例打开第二个项目，按成功分析的工程路径验证收到的事件。

最终针对性检查 7 项全部通过，用时 2.26 秒。全量串行 CTest 共 1096 项，全部通过，用时 77.05 秒。原生检查将工程、HDL 源和约束复制到系统临时目录。同一个测试进程先后完成 `Cold 工程.ocdc` 和 `Running 工程.ocdc.json` 的分析，主窗口连续可见四秒，随后正常退出。更新后的本地应用签名校验通过，架构为 arm64，包内类型声明与 `.ocdc` 一致。启动检查和串行回归结束后均无 OpenCDC 测试进程。

早期检查使用桌面目录下的样例时，文件事件已到达应用，分析线程在打开 HDL 文件时超时。通过的原生检查覆盖系统临时目录中的文件。它没有验证本机桌面目录的访问行为，也没有修改 Finder 默认打开方式。
