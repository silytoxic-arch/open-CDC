# macOS 原生打开失败诊断

2026-12-12。应用仍使用 0.96.1 / 623e3f1 候选包，Strict 策略 291。本轮只修改本地检查器，不重打 DMG。

## 当前读取证据

同一实际安装包在原 Desktop 公开 fixture 上，本轮冷打开 clean/sync.ocdc、暖打开 unsafe/tap.ocdc 均通过（6.265 秒）；交换顺序也通过（5.551 秒）。两份 project.f 均为 33 字节普通文件，不是 FIFO 或符号链接。没有点击授权、选择文件夹、修改或重置系统权限。两次都在采样触发前结束，因此没有取得历史故障的调用栈。

这些结果说明读取等待是间歇出现的，不能推翻上一轮 unsafe/project.f 暖打开超时的记录，也不足以证明某种 TCC 原因或根治。候选包仍不提升为 Latest。

## 检查器改动

设置 `OPENCDC_MACOS_CHECK_DIAGNOSTICS` 后，工程打开未取得成功回执时，检查器在关闭自己启动的应用前创建独立 UUID 子目录（权限 0700），保存：

- open.json：本次工程路径、自有实例 PID、是否中断及是否已退出。
- status.json：应用最后写出的阶段和实际等待输入；未取得状态时不伪造。
- sample.txt / sample.log：对仍活着的自有实例执行两秒 `/usr/bin/sample`。等待最多五秒，随后终止仍在运行的采样任务。已中断或应用已退出时跳过采样。

默认不启用诊断；成功检查不创建诊断目录。诊断失败只输出错误，不把失败打开变成成功。证据留在指定本地目录，原有临时成功回执仍由检查脚本清理。检查器不读其他应用、不操作系统授权。

```sh
OPENCDC_MACOS_CHECK_DIAGNOSTICS=/private/tmp/opencdc-native-diagnostics \
OPENCDC_MACOS_CHECK_COLD_PROJECT="$FIXTURE/clean/sync.ocdc" \
OPENCDC_MACOS_CHECK_WARM_PROJECT="$FIXTURE/unsafe/tap.ocdc" \
  bash tools/macos/check-app-launch.sh "$INSTALLED/OpenCDC.app"
```

## 实际验证

Objective-C helper 通过 `-Wall -Wextra -Werror` 编译，shell 通过 `bash -n`。原生检查与故障注入从 /private/tmp 执行。

用临时目录下真实 FIFO 构造暖打开阻塞，冷打开仍用正常 clean 工程。检查器在 24.274 秒内按预期退出 1；保存的状态为 waiting-input，等待输入准确指向 FIFO，元数据 PID 属于尚活着的自有测试实例。真实采样含 open / __open 及 readProjectInput、readFileList 等栈；UUID 目录权限验证为 0700。随后实例正常退出，GUI 峰值一，残留零。此为诊断能力的故障注入，不能称作复现了 Desktop 普通文件的历史 OS 等待。

启用同一诊断功能，在原 Desktop fixture 正常冷暖打开通过（5.549 秒，退出 0），确认未创建诊断目录。GUI 结束无残留。未改变应用二进制或 CDC 引擎，因此沿用上一轮 1211 项分组 CTest 和实际候选包 CLI 验证；本轮没有冒称重新运行完整回归。未推送 GitHub，其他平台暂停。

完整本地证据：build/macos-release-43e4a50/native-open-diagnostics。
