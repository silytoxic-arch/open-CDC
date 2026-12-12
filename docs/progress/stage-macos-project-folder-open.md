# macOS 工程文件夹打开

此前的复制安装测试中，桌面工程关联文件曾出现打开超时。本次最初用原路径和版本 95821ba 运行，工程冷启动和连续打开均正常。随后在新构建中，后台启动和前台启动都再次超过 20 秒，应用均正常退出。前台进程采样显示，系统调度线程停在关联文件清单的 open 调用，加载线程等待读取任务，界面线程继续运行。仅切换到前台不足以解决问题。本机系统日志存储无法读取，尚不能确认系统调用等待的根因。

Apple 对[桌面文件访问](https://developer.apple.com/documentation/bundleresources/information-property-list/nsdesktopfolderusagedescription)的说明区分了单文件的隐式选择与目录内容访问。[隐私机制说明](https://developer.apple.com/videos/play/wwdc2023/10053/)建议通过系统文件选择器选择需要访问的文件或文件夹。单独打开工程清单不应被等同于明确选择全部关联文件。

本次增加可选的 File → Open Project from Folder… 入口。应用先展示系统目录选择器，再从所选位置展示项目文件选择器，然后调用现有后台打开和分析流程。取消任一选择器不会更改工程和结果。忙碌期间禁用该入口。等待读取的状态提示同时说明可以取消后使用此入口。

此功能没有修改系统权限设置或尝试自动批准访问请求。它是显式选择工程目录的恢复途径，不能保证解决所有访问失败。目录外依赖、系统拒绝的权限和磁盘或网络故障仍可能影响加载。

## 本机验证

macOS 15.3.1 arm64，Qt 6.10.3，部署目标 macOS 14.0。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release -R 'gui.(project_folder_open|blocked_project_read|background_reload)' --output-on-failure
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
```

选择器自动化使用临时工程副本和 Qt 非原生对话框，覆盖目录选择取消、文件选择取消、从选中目录定位项目、实际分析、忙碌禁用和结束后恢复。它验证应用流程，不证明系统已授予受保护目录访问权限。后台读取阻塞及重载测试也通过。

此前测试脚本只调用 selectFile，未可靠填写已显示的文件选择器输入框，导致测试超时。参照已有选择器测试补齐输入框后，三项专项测试全部通过，总用时 3.23 秒。

全量 CTest 共 1,121 项，全部通过，用时 48.68 秒。163 项桌面测试串行运行，采样进程峰值为 1，结束后无残留桌面测试进程。
