# macOS 挂起读取容量与恢复验证

## 原生 Desktop 复测

使用当前已验证的 9be1be8 应用、自己创建的最小工程，通过 Launch Services 冷打开 Desktop 中的 sync.ocdc。仍在嵌套 project.f 的读取阶段超过观察窗口，尚未进入 HDL 分析；应用正常退出，没有遗留进程。文件类型核对为普通文件，不是 FIFO。

同一 fixture 的 sync.ocdc 和 project.f 在独立 POSIX 探针中 stat、O_EVTONLY 打开、O_RDONLY 打开与读取均成功。应用 Info.plist 已包含 Desktop、Documents、Downloads 的用途说明。当前证据不能确证 TCC 策略或系统提示根因，也没有修改系统授权。

额外检查了“删除当前工作目录会令后台加载异常逃逸”的假设。该场景实际得到正常 PRJ-OPEN，未复现异常穿过 Qt；未据此加入假定的异常修复或相关失败测试。

## 新增回归

`gui.project_read_capacity` 使用真实 FIFO 打开阻塞，验证现有四个挂起 OS 读取的容量上限和恢复流程：

1. 先完成一个有效工程分析，保留结果引用。
2. 依次打开四个各自包含独立 FIFO 文件清单的工程。每次等待 UI 指明实际文件，再取消；OS 打开仍未返回。
3. 第五次打开请求必须及时结束，并以 PRJ-OPEN 提示先前读取仍在等待；控制器不能滞留为 busy，先前结果不能被替换。
4. 保持 FIFO 写端打开以释放所有挂起调用，经过有界重试，在同一窗口重新打开有效工程并完成 CDC 分析。
5. 失败路径也尝试配对 FIFO 打开，测试只操作临时目录。桌面测试继续使用统一资源锁。

定向 CTest 通过，实际用时 4.79 秒。完整 CTest 1,149 项全部通过（56.14 秒）；166 项桌面测试串行执行，监测最多一个 OpenCDC 应用进程，结束后无残留。这是读取等待、取消和容量释放的回归保障，不宣称修复 Desktop 系统访问等待。没有修改分析器、GUI 正常读取实现、严格退出码或策略 282。

## 命令与交付

```sh
cmake --build "$BUILD" -j 6
LC_ALL=en_US.UTF-8 ctest --test-dir "$BUILD" -R '^gui.project_read_capacity$' --output-on-failure
ctest --test-dir "$BUILD" --parallel 6 --output-on-failure --no-tests=error
```

仅在本机 macOS arm64 Release 构建执行。本轮只增加验证入口和回归，不重复分发安装包；最新用户软件仍为 9be1be8。
