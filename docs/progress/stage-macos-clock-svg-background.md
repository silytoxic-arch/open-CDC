# macOS 时钟图的后台 SVG 导出

在基线 `d937b75` 上，占用后台工作线程后从时钟树工具栏导出 SVG，工具栏仍在界面线程直接写文件。新增回归用例复现了这个行为。

时钟族、直接连接、CDC 方向页和单方向的 SVG 现在通过现有后台任务生成和写入。打开保存对话框前记录图形、所选项、筛选和计数。导出时可继续浏览，保存的文件与发起导出时的图一致。若保存期间分析结果或工程输入路径发生变化，应用提示重新导出。

后台写入会核对目标和工程输入。用例在任务排队后才将导出路径链接到活动工程文件，验证工程内容完好并显示导出错误。关闭窗口时，正在进行的导出会完成后再退出。

## 本机验证

环境为 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3 和 Release 配置，启用编译警告即错误。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --target opencdc-gui --parallel 3
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error -R '^gui\.(background_(clock_svg_export|schematic_export|export)|clock_(topology|pair_review|relation_sources))$'
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
OPENCDC_MACOS_STAGING_ROOT="$workspace" cmake --build build --config Release --target opencdc-macos-app-checked
```

定向 CTest 通过 7 项，含 Strict CDC 夹具，耗时 25.45 秒。全量 CTest 串行通过 1,095 项，耗时 76.16 秒。时钟图回归覆盖四种 SVG 范围、保存对话框期间切换视图、后台导出期间继续导航、目标文件保护和完成后退出。

签名包在临时 RAM 卷上完成验证。测试只打开一个本机实例，主窗口连续可见四秒，实例正常退出后发布新包。发布后的可执行文件摘要已更新，应用通过 arm64 架构和严格签名校验。临时卷已卸载，验证结束时无 OpenCDC 进程。
