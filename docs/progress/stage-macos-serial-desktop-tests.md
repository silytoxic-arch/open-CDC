# macOS 桌面回归测试调度

macOS 一键构建会并行运行 CTest。以前桌面回归和已安装应用的冒烟测试都可以单独占用一个并发任务，导致多个 OpenCDC 测试实例同时运行。现在每次 CTest 运行中，所有 `gui.*` 用例和 `package.install_smoke` 共用一个桌面资源锁，核心和 CLI 用例继续并行。仅构建 CLI 时无需桌面锁。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3、CTest 4.0.2，Release 配置。

```sh
cmake --build build --config Release --parallel 5
ctest --test-dir build -C Release --show-only=json-v1
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
```

- 检查 CTest 注册表，161 项会启动 OpenCDC 的用例都持有同一资源锁。CLI、核心和只检查部署文件的用例可并行调度。
- 6 路并发全量回归通过 1,103 项，用时 44.32 秒。按测试编号核对开始和完成事件，161 项桌面用例逐个执行，其间有 902 项核心用例与 36 项 CLI 用例并行。
- 测试运行期间采样进程表，观测到的 OpenCDC 进程峰值为 1。回归开始前和完成后均无 OpenCDC 进程。
