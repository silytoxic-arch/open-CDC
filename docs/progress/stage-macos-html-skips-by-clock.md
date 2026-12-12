# HTML 按时钟复核黑盒跳过连接

HTML 的 `Clocks` 表按时钟显示黑盒跳过数。点 `Review` 可查看使用该采样时钟的存储连接和使用该参考时钟的定时输出，逐条跳转到原始记录。每条连接对同一时钟只计一次，多个已知采样时钟各自可查。没有已知采样时钟或无法唯一匹配参考时钟的连接，仍可在原始跳过表里复核。桌面时钟树也按唯一名称关联定时输出。

计数包括超出 HTML 预览上限的连接。报告说明可跳转的条数，完整记录可在 JSON 和桌面界面中查看。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 配置启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
```

- 两项报告测试、CLI 严格验收、桌面跳过连接和时钟树测试通过。覆盖双采样时钟、同一采样时钟的多个边沿、同名参考时钟和超出 HTML 预览上限的连接。
- MultiBoot 的 86 个反向链接，以及双时钟示例的 3 个反向链接，均与 JSON 的目标和时钟匹配。两个项目的 JSON 分析结果与前一构建一致。
- 全量 CTest 串行通过 1,102 项，用时 67.01 秒。测试前后均无 OpenCDC 进程。
