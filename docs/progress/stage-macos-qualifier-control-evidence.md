# 数据限定控制的实际寄存器依赖

2026-12-11，基线 `1e62aad`，macOS arm64 0.96.1；Strict CDC 策略保持 **291**。

## 行为

原理图原先仅保存同步器输出名字，再将它直接连到捕获寄存器的 `EN/SEL`，省略中间控制寄存器；还用捕获域的时钟标记同步器抽头。现在在限定数据识别成功后，独立记录实际寄存器输入依赖。绘图、路径详情、HTML 和 JSON 共用这份证据。识别规则、同步级数、验收条件和指纹不依赖展示追踪。

- 实际同步器抽头标为 Qualifier；后续状态标为 Control FF，不当成额外同步器级数。
- 每个节点使用物理寄存器位、真实采样时钟与源码位置，保留采样沿；多个可能时钟/沿不伪装成单一时钟/沿。
- 边区分 data、enable、synchronous reset，注明导线、反相导线或经过组合逻辑。组合逻辑边只是寄存器输入依赖，省略其他输入，不声称直接电气连接或已验证协议。
- 独立总线同步器的并行位共用一个寄存器块，逐位事实保留在边提示和报告中；同一 packed 向量内代表先后采样的位及额外控制状态分别绘制。
- 只读取实际控制引用的物理位，不以源位区间包络代替精确依赖。多抽头比较使同步链在较早抽头终止时，后续真实状态仍按控制寄存器显示。
- 追踪使用既有控制回溯深度，并有 512 次工作/128 条依赖的展示预算；达到上限时，界面标题、详情、SVG 和 HTML 明确提示 Control trace incomplete。这个标记只描述展示证据，不改变分析覆盖率或协议审查结论。

JSON 在有证据的路径增加可选 `qualifierControl`：代表根、实际抽头集合、同步器来源路径、是否完整及逐条依赖（物理位、时钟、采样沿、位置、引脚、导线/反相属性）。旧字段保留；无合格限定的路径没有该字段。源数据稳定窗口、握手时序仍未验证；合法限定正例严格退出 5，违规反例退出 3。

## 验证

- 新增物理位/重定时/截断测试 3 项，1579 个断言通过；全部原理图测试 20 项、33315 个断言通过。
- 加强既有 320 个采样时钟及 312 个控制重定时工程的 CLI 检查，断言实际控制节点、正确时钟/沿及不存在跳过控制寄存器的直接连接。
- 对上一实际安装包重新分析相同 632 个工程，1264 份普通/严格报告；除可选证据字段外，完整 CDC 内容和严格验收对象逐项一致，退出码全部一致。
- 本轮 SV 65 项、ao486 11 条路径检查、VHDL 49 项均通过。引擎此后未改变；FIFO 展示合并修正由完整原理图测试验证。
- 首次完整回归发现旧 FIFO 展示测试预期整字节点直接关联；调整并行位合并后该测试和全部原理图测试通过。保留初次失败日志，不以修改预期掩盖绘图退化。
- 最终完整 CTest：1204/1204 通过，112.028 秒；183 项 GUI，应用进程峰值 1、结束残留 0。实际安装包记录见独立发行证据。

证据目录：`build/macos-release-43e4a50/qualifier-control-evidence`。构建和运行从 `/private/tmp` 执行；每次 GUI 验证只允许一个应用进程。未推送 GitHub，其他平台暂停。Desktop 嵌套输入读取等待仍未根治，用户确认此前没有操作即自动完成，因此不能认定授权已生效；此版本仍作为候选包，不替换 Latest。

## 命令与实际安装包

验证环境：macOS 15.3.1 (24D70)、arm64、Apple clang 17.0.0、CMake 4.0.2、Qt 6.10.3；Release，应用最低部署版本 macOS 14.0。

下列命令均从 `/private/tmp` 执行，构建目录为 `/private/tmp/opencdc-recovery-build-bw0wq6ie/build`，对应测试源码目录为其相邻的 `source`。GUI 通过单进程监测包装器执行并保存真实退出状态。

```sh
cmake --build /private/tmp/opencdc-recovery-build-bw0wq6ie/build --parallel 4
/private/tmp/opencdc-recovery-build-bw0wq6ie/build/bin/opencdc_tests '[schematic]'
ctest --test-dir /private/tmp/opencdc-recovery-build-bw0wq6ie/build --parallel 3 --output-on-failure --no-tests=error
bash /private/tmp/opencdc-recovery-build-bw0wq6ie/source/tools/ci/sv-corpus.sh /private/tmp/opencdc-recovery-build-bw0wq6ie/build/bin /private/tmp/opencdc-core-scale/corpus-sv
bash /private/tmp/opencdc-recovery-build-bw0wq6ie/source/tools/ci/vhdl-corpus.sh /private/tmp/opencdc-recovery-build-bw0wq6ie/build/bin /private/tmp/opencdc-core-scale/corpus-vhdl
COPYFILE_DISABLE=1 cpack --config /private/tmp/opencdc-recovery-build-bw0wq6ie/build/CPackConfig.cmake -G DragNDrop -B /private/tmp/opencdc-control-provenance/package
```

实际 DMG 只读挂载后复制到独立验证目录，再卸载；`codesign --verify --deep --strict`、arm64 架构与最低部署版本检查通过。用包内 CLI 执行 `qualifier_capture_clock.py`（320 工程/640 次）、`retimed_qualifier.py`（312 工程/624 次）及 `check-ao486-qualifier-clocks.py` 全部通过；包内应用原生 Cocoa `--qualifier-clock-view-test` 320 场景通过，14.181 秒，峰值 1、残留 0。`check-app-launch.sh` 的 Launch Services 冷/暖测试同一 PID 完成两个临时工程分析，显示窗口 4 秒后正常退出，6.1 秒，峰值 1、残留 0。未把这些临时工程测试当作 Desktop 权限问题已修复的证据。

安装包对应代码提交 `691dfe8`：`OpenCDC-0.96.1-macos-arm64-691dfe8.dmg`；SHA256 `506c188bf07db242cbfb940710c9b3a912ce3cbb6daf1caa8cf61bf559fa54c6`。独立 `release.json` 记录安装包位置、哈希、实际测试结果及未解决限制。当前提交只补充发行验证文档，不改变已打包代码。
