# 核对同一接收位的组合分支覆盖

基线为本地提交 `cfd9aaa`，OpenCDC 0.96.1、Strict CDC 策略 75。同步控制只出现在一个内层多路选择器时，外层另一条分支仍可把源总线直接送到同一接收位。源总线同时接到同一选择器的两个数据输入，也有类似问题。基线在两个场景都报告限定数据。

策略 76 回溯可把源数据送到每个接收位的组合分支。一个同步选择可以覆盖它能够切断的传输分支。选择器的两个数据输入都能传递该源时，分别检查各分支中的控制证据。不同分支的局部选择可以使用相同的同步路径共同覆盖该接收位。控制表达式也可能读取源数据。同步请求作为与门的另一个输入时，可阻断该依赖。共享寄存器使能和已识别的与门限定仍参与检查。追踪达到上限时，该候选的分支覆盖视为未确定。数据稳定性与握手时序仍需复核。

## macOS 验证

- macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，本机 921 项 CTest 全部通过。
- 六个定向用例覆盖单条内层分支受控、外层绕行、同一选择器两个数据输入均可传输、每个内层分支各自受控，以及同步位在选择表达式里充当与门和或门输入。三个可绕过同步控制的用例报告 CDC-003，另外三个继续报告限定数据并阻断待验证的协议。
- 按三级同步要求对照 Cam2DVI、Chiplab、SURF FIFO 和 SURF PGP3。各路径的同步器类型与策略 75 一致。
- DMG 和 tar.gz 通过 SHA-256 校验。打包的 CLI 和采用 ad hoc 签名的 Cocoa 应用均通过六个定向用例。默认 60 Hz 的 Cam2DVI 整板保持 20 个时钟、7,006 个已解析寄存器、243 条跨域路径及相同路径详情。


## 真实工程对照

用策略 75 和 76 的本机 CLI 分别对固定工程运行 `analyze --require-clean --json --suggest-sdc`。109 个配置的严格验收最终判定、诊断、时钟分析、路径总数和建议 SDC 一致。14 个配置的 CDC 详情有变动。

| 工程配置 | 分析变化 |
|---|---|
| MiSTer Template、NES、SNES、Atari800、C64、Genesis | 每套配置两条帧缓冲尺寸路径恢复报告 CDC-003。帧缓冲模式能经独立分支写入尺寸，原先引用的帧结束同步位只覆盖另一分支。 |
| MiSTer ao486 | 27 条 VGA 路径缺少覆盖所有数据分支的同步控制证据。 |
| BrianHG DDR3 DECA 图形工程 | 25 条扫描行缓存寻址和窗口控制路径恢复报告 CDC-003。缓存更新还取决于视频复位、渲染状态和像素格式。 |
| Chiplab | 发送状态缓存的七条路径恢复报告 CDC-003。RTL 每拍写入当前地址，原先识别的请求只参与地址更新逻辑。 |
| Microwatt 两套 Arty 约束 | 每套配置五条 JTAG 请求下游路径恢复报告 CDC-003。 |
| Ibex Arty | 一条 DMI 请求到 SBA 控制状态的路径保留 CDC-003 和未知时钟关系待复核。 |
| Taxi、Corundum | 各两条 PTP 数据路径保留握手分类。小数偏移和相对偏移分别关联各自的请求与应答。 |

语料脚本受影响的 14 项均按实际输出核对。Taxi 的原有诊断和风险计数随同步结构总数一并校准。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -B "$PWD/qualifier-branch-packages"
```
