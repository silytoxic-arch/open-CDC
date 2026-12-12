# 黑盒跳过连接的采样时钟报告

HTML 的黑盒存储连接表显示目标寄存器的采样时钟、边沿和未解析状态。JSON 在已有跳过连接条目中使用现有的 `captureClocking` 对象。桌面明细、时钟图归属和两种导出复用同一份寄存器建域证据。锁存器没有寄存器采样边沿，定时输出仍使用自身的参考时钟字段。JSON 格式版本和 Strict CDC 策略沿用现有版本。

## 本机验证

macOS 15.3.1 arm64、Qt 6.10.3，Release 构建启用编译警告即错误。

```sh
cmake --build build --config Release --parallel 5
"$cli" analyze "$project" --quiet --json "$json" --html "$html"
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --output-coverage-test "$fixture"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
```

- 缩减工程验证了同一黑盒数据连接的上升沿、下降沿、未解析寄存器、锁存器和定时输出。旧 HTML 没有采样时钟列，旧 JSON 没有对应字段。新单元测试通过，HTML 与 JSON 逐条和 RTL 寄存器建域对象一致。
- MultiBoot 的 86 条黑盒寄存器跳过记录均成功校验。移除新增的记录字段后，CDC、时钟、诊断、RTL、展开和验收 JSON 与上一版一致。严格 CDC 继续以退出码 5 标记覆盖缺口。
- 原生桌面覆盖测试和全量 CTest 通过，共 1,102 项，用时 69.38 秒。测试前后均无 OpenCDC 进程。
