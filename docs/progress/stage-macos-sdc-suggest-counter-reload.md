# macOS 同步重载计数器时钟建议

基线为本地提交 `5abc028`。递增计数器从 2 计到 7 后重新加载 2，递减计数器从 9 计到 4 后重新加载 9。旧版把这两个输出及依赖它们的下游分频都留待人工复核。

从 RTL 核对固定终值比较、加一或减一以及同步加载的常量。可以从数据多路选择器或从寄存器的同步复位信息取得重载值。位输出如果按自身二进制周期重复，则使用这个周期。否则在计数区间和重载跳变上核对上升和下降沿，只有每个重复周期各出现一次时才建议三边沿 SDC。初值越界、运行时重载值、不规则多脉冲、缺少主时钟波形或边沿下标超出 SDC 支持范围时，仍提示人工复核。Strict CDC 策略沿用 249。

## 仿真与回读

主时钟周期为 10 ns。Icarus Verilog 13.0 从主时钟第一次上升沿起计时。默认和 Quartus 皮秒模式的 SDC 回读都与仿真一致。

| 时钟 | 首次上升 | 上升后的首次下降 | 周期 |
|---|---:|---:|---:|
| 递增计数器 `up_count[1]` | 20 ns | 60 ns | 60 ns |
| 递减计数器 `down_count[2]` | 10 ns | 50 ns | 60 ns |
| `up_count[1]` 下降沿驱动的 `child` | 0 ns | 60 ns | 120 ns |

递增计数器上电为 3，所选位为高，在主时钟第一次上升时先下降，驱动下游在 0 ns 上升。递增计数器从 7 重载为 2 时所选位保持为高。递减终值通过具名信号传入 IR 的同步复位分支。对照中的非零重载多脉冲仍只生成复核提示。

独立枚举状态范围 0 到 63 内的全部连续区间、六个位、两个方向和全部有效初值。549,120 组的实际跃迁与周期、占空比和首次上升计算一致。回归测试另外覆盖重载范围包含多个完整二进制周期、范围外启动和运行时可变的重载值。

## 本机验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 8
build/bin/opencdc_tests '[sdc-suggest],[constraints],[clock]'
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B pack
hdiutil verify pack/OpenCDC-0.96.1-macos-arm64.dmg
```

定向测试通过 195 个用例及 3,603 条断言。

完整 CTest 通过 1,065 项，用时 36.49 秒。只读挂载 DMG 后，包内 CLI 的 SDC 与 HTML 导出和回读、Cocoa 后台导出、200 时钟 JSON 和 800 时钟矩阵均通过。CLI 和桌面应用均为 arm64，最低部署目标为 macOS 15.0。镜像完整性、应用签名和 SHA-256 均通过校验。

`OpenCDC-0.96.1-macos-arm64.dmg` 的 SHA-256 为 `a702a7a28654143361b4ba28b8e5934a0d26f9ba992fbe46708d0052e3d53a5a`。

用 `analyze --quiet --require-clean --json … --suggest-sdc …` 对照 109 个固定 SystemVerilog/VHDL 工程配置及 Cam2DVI 整板。排除启动和运行时间后，110 项的分析 JSON、诊断顺序、退出码和建议 SDC 均与基线一致。Cam2DVI 整板包含 243 条 CDC 路径。
