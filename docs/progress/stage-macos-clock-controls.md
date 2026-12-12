# 时钟控制信号的覆盖检查

基线为本地提交 `5fa3ad6`，版本为 OpenCDC 0.96.1。时钟分析已经识别门控使能和时钟复用器选择信号。基线的覆盖检查没有沿这些信号追踪到驱动源，使能位于环路、选择信号无驱动的两个缩减工程均通过严格验收。

Strict CDC 策略 26 复用组合依赖追踪来检查时钟控制。同一控制位的查询只执行一次，与数据和输出路径共享已有的诊断去重。环路使用 `GR-COMB-LOOP`，无驱动控制使用 `CDC-UNDRIVEN`。这两个缩减工程的验收退出码均从 0 变为 5。时钟复用器的选择值可由连线追溯到常量时，时钟分析只跟随被选中的输入。

## macOS 验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。**876/876 项 CTest** 通过。回归覆盖门控使能的别名环路、经过逻辑反相的无驱动选择信号、正常使能和两种极性的固定选择端。附加缩减工程验证了门控控制中的组合单元环路。
- 比较了 **109 个固定工程配置**。CDC 路径、严格验收结论和 2,860 条 `CDC-UNDRIVEN` 与基线一致。Template、NES、SNES、Atari800 和 C64 的 MiSTer 配置各有 2 个寄存器取消门控标记，ao486 有 16 个。它们的 `cyclonev_clkselect` 实例将高位选择信号固定为 1，视频时钟仍由低位动态选择，寄存器保留复用标记和相同的时钟来源。[Template MiSTer 原始 VGA 连接](https://github.com/MiSTer-devel/Template_MiSTer/blob/e901a9fa6548f4eb024619357b89d48be94fd9f8/sys/sys_top.v#L1344) · [ao486 原始 HDMI 连接](https://github.com/MiSTer-devel/ao486_MiSTer/blob/628ddbcb101f836812981b06367b5080161fad4f/sys/sys_top.v#L1264)
- DMG 和 tar.gz 通过 SHA-256 校验，包内 CLI 与本机构建逐字节一致。DMG 应用通过本地临时签名核验，包内 CLI 和原生 Cocoa 应用在五个正反用例给出一致的验收结果。完整 MiSTVGA 与 Cam2DVI 默认 60 Hz 配置的分析数据与基线一致。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/clock-control-packages"
```
