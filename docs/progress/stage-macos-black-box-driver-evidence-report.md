# macOS 报告中的不完整黑盒驱动证据

桌面 **Report** 显示需要复核的黑盒输出跳过连接数。点击入口打开全工程范围的 **Incomplete driver evidence**，并清除旧的实例或时钟族筛选。没有不完整证据时不显示该入口。

导出的 HTML 首页显示不完整证据占全部黑盒跳过连接的比例，并链接到按目的寄存器及定时输出排列的索引。索引定位原报告行，保留完整表与实例索引。超过既有 HTML 明细上限的连接仍计入总数；报告注明可见条数，JSON 与桌面明细提供完整记录。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --output-coverage-test "$fixture"
build/bin/opencdc analyze "$project" --require-clean --quiet --json "$json" --html "$html"
```

- 两项报告单元测试通过，覆盖部分及完全未归因、定时输出导航、完整证据排除和超出 HTML 上限时的计数及链接。
- MultiBoot 的 86 条黑盒跳过记录中，50 条驱动证据不完整。逐一比对 JSON 和 HTML，50 条索引均对应唯一存在的原始明细行。对照上一构建，CDC、时钟、验收、诊断、RTL 及展开的 JSON 内容一致，严格验收退出码为 5。
- Cocoa 报告导航回归通过，验证从实例范围切换到全工程的不完整证据明细。完整 CTest 串行通过 1,101 项，用时 68.44 秒。验证前后均无 OpenCDC 进程。
