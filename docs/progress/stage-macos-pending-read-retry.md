# macOS 同一路径等待期间的读取重试

2026-12-11；基线 `e59579d`（上一安装包代码 `691dfe8`），应用 0.96.1，Strict CDC 策略保持 291。

## 实际故障与范围

对上一实际安装包再次通过 Launch Services 打开 Desktop 下的公开 clean/sync.ocdc：23.848 秒未得到分析回执，状态为 waiting-input，路径仍是 project.f。清单和 project.f 均为普通文件、不是符号链接或 FIFO，文件标志为 0。采样捕获后台线程位于系统 open/__open；检查器正常退出应用，峰值 1 个进程，结束残留 0。这证明本次仍有系统读取等待，不能证明其根因为 TCC、磁盘、文件提供程序或某一种授权状态。此前用户明确反馈没有操作、自动完成，仍按间歇性自动恢复记录。

另发现可独立修复的应用问题：取消加载只停止等待线程，不会中断尚未返回的 OS 打开。重复打开同一路径会叠加系统请求，四次后耗尽原有四个读取名额，继而阻止可正常读取的其他工程加载。

## 修复

macOS GUI 的隔离读取增加最多四个待完成路径的注册表，按准确路径拼写索引，不做可能改变符号链接含义的 '..' 化简或额外文件系统规范化。同一路径已有请求时，后续调用等待其完成；取消仍由当前请求自己的 token 控制，状态通知和结果发布仍受请求代次保护。

完成通知不包含文件内容、异常或诊断。旧请求退出并关闭描述符后，重试会重新打开文件。这样既不重复叠加阻塞打开，也不复用旧请求的内容、已替换的 inode、取消状态或错误。锁只保护注册表，系统 open/read 在锁外执行。隔离任务只持有路径、token 和标准库状态，不访问 Qt 或控制器；注册表按进程生命周期保留，以容纳可能跨越 Qt 静态析构的系统调用，完成后删除条目。

四个不同路径的全局容量限制继续生效。此改动不能中断 OS 系统调用、代替实际文件夹授权或保证所有前端/厂商输入的系统读取可取消；Desktop 初次读取等待仍须单独验证。CLI、CDC 引擎、项目和报告格式、验收策略均不变。

## 回归

新增 gui.project_read_retry 使用临时目录内的命名管道稳定制造 open 等待：同一路径连续六次打开/取消，核对旧结果保持、每次等待可取消、之后可分析另一个可读工程。最后在新的重试等待期间，把原路径替换为有效的普通文件列表，经旧 FIFO 的硬链接释放原打开，并写入不可用的旧内容；要求真正分析替换文件的 retry_top.a→retry_top.m 两拍同步，不能复用旧内容或取消异常。

同一新测试配合旧控制器稳定失败（19.183 秒，读取容量耗尽）；已核对该控制器与基线 Git 源码逐字节一致。新实现通过（8.00 秒）。已有四不同路径容量、文件夹恢复、阻塞取消和后台重载也通过；专项共 5/5，27.328 秒，应用峰值 1、残留 0。

最终完整 CTest 1205/1205 通过，122.228 秒；184 项 GUI 测试，应用进程峰值 1、结束残留 0。实际 DMG 和原生前后对照记录保存于独立发行证据。此为 GUI 读取调度修复；不以旧语料结果冒充本轮语料运行，也不把临时 FIFO 的成功归因于系统权限修复。

构建和测试从 /private/tmp 执行，macOS arm64 Release。用户工作区保留源码，其他平台暂停，未推送 GitHub，Latest 不替换。证据目录：build/macos-release-43e4a50/pending-read-retry。

```sh
cmake --build /private/tmp/opencdc-recovery-build-bw0wq6ie/build --target opencdc-gui --parallel 4
ctest --test-dir /private/tmp/opencdc-recovery-build-bw0wq6ie/build -R '^gui\.(project_read_retry|project_read_capacity|blocked_project_read|project_folder_recovery|background_reload)$' --output-on-failure --no-tests=error
ctest --test-dir /private/tmp/opencdc-recovery-build-bw0wq6ie/build --parallel 3 --output-on-failure --no-tests=error
```

## 实际安装包与未通过的 Desktop 门禁

macOS 15.3.1 (24D70)、arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3；应用最低部署版本 14.0。通过 CPack DragNDrop 生成包，只读挂载后复制到独立验证目录并卸载；deep/strict 签名、arm64 与最低部署版本检查通过。

- 包内 Cocoa 重试测试通过，8.726 秒，峰值 1、残留 0；第三秒附近采样的调用图仅有一个线程阻塞在 __open，其他等待者没有再发起同路径打开。原始 sample 与提取的线程记录均保留。
- 包内 Cocoa 四不同路径容量测试通过，5.122 秒，峰值 1、残留 0。
- Launch Services 在同一 PID 完成临时 clean/sync.ocdc 和 unsafe/tap.ocdc 的冷/暖打开，窗口可见四秒后正常退出；6.734 秒，峰值 1、残留 0。
- 实际包内 CLI 对照上一包：洁净用例普通/严格均 0；需审查用例普通 0、严格 5；多位未同步数据用例普通/严格均 3。完整 CDC 对象与严格验收对象一致。初稿误把单比特 CDC-002 的 warning 当成 error，校验器断言失败；检查既有 CLI 合约后保留该初稿，使用独立八位 CDC-003 error 反例验证 3，未改变软件规则或严重性。
- **Desktop 原生打开门禁仍失败**：新包等待同一个 project.f，21.596 秒后正常退出（峰值 1、残留 0）。与旧包的 23.848 秒等待对照，不能把重试修复称为首次 Desktop 访问已恢复，也不自动批准或重设权限。

打包命令（仍从 /private/tmp 执行）：

```sh
COPYFILE_DISABLE=1 cpack --config /private/tmp/opencdc-recovery-build-bw0wq6ie/build/CPackConfig.cmake -G DragNDrop -B /private/tmp/opencdc-desktop-open-diagnosis/package
QT_QPA_PLATFORM=cocoa /private/tmp/opencdc-desktop-open-diagnosis/installed/OpenCDC.app/Contents/MacOS/OpenCDC --project-read-retry-test /private/tmp/opencdc-recovery-build-bw0wq6ie/source/examples/smoke/smoke.ocdc.json
```

安装包代码提交 c8401d5，文件 OpenCDC-0.96.1-macos-arm64-c8401d5.dmg，SHA256 dd314e02a3fec0d5634c7ff6a32b497046e3500153efd8a958bcf24c9d37225c。发行证据 release.json 将 scoped 回归通过与 Desktop 门禁失败分别保存，候选包不提升为 Latest。本次文档补充不改变已打包代码。
