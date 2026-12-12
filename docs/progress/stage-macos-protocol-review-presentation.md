# macOS 未验证协议的审查判定展示

## 问题与结果

实际 smoke 工程的 qualified-data 路径没有规则违规，原始 status 为 safe，但协议条件尚未验证，Strict CDC 仍会阻断。旧界面及 SVG 把这条路径标为绿色 Safe，状态栏和时钟流图审查导航也没有包含它，容易把规则清晰与协议已验证混为一谈。

新增只读 reviewStatus()：只有原始状态为 Safe 且 hasUnverifiedProtocol() 为真时，审查判定显示 NeedsReview。其他原始判定保持优先级，普通两拍同步器仍显示 Safe。规则豁免不会证明独立的协议条件。

路径列表列名改为 Review status，使用同一判定着色和筛选。详情顶部提示协议条件未验证，并独立保留原始 Rule status。时钟树、方向流图的审查计数和路径跳转、主窗口摘要、原理图重点连线/端点、SVG，以及可读 HTML 报告均采用审查判定。HTML 在限制路径数量时也保留没有规则命中但协议未验证的路径，并保留原始规则状态。

原始 CdcPath.status、规则命中、验收策略 280、分析算法不变。JSON、CSV 和 CLI 规则摘要继续保留原始规则状态，原有 summarizeClockPairs() 不改变含义；新增显式的审查计数供可读展示使用。因此机器字段的 needsReview 与界面审查总数可能不同，未验证协议在机器证据和严格阻断项中独立存在。CSV/JSON 不新增字段或改变格式。

## 测试与对照

环境 macOS 15.3.1 arm64，Apple Clang 17，Qt 6.10.3，最低部署目标 14.0。

新增 gui.protocol_review 对实际工程进行分析，选择规则状态为 Safe 但协议未验证的路径，检查黄色行、详情理由、安全/审查筛选、时钟方向审查跳转、原理图标题和独立 SVG，并用正常两拍同步器作安全对照。还核对状态栏计数和受限 HTML 报告没有隐藏协议路径。

共享模型测试覆盖 ProtocolUnverified 状态、StructureRecognized 状态下独立的未验证协议、完整规则豁免、风险和违规优先级；实际 qualified-data RTL 的 SVG 与端点颜色采用审查判定。计数测试确认原始规则汇总不变而审查计数包含协议。四项专项测试 110 条断言通过。

首轮 HTML 回归原预期只保留有规则命中或原始状态非 Safe 的路径，新增判定正确保留了另外两条协议路径，导致旧数量断言失败。更新断言以显式包含独立的协议条件，未删除原断言范围。最终完整 CTest 1,133/1,133 通过，用时 51.56 秒；165 项桌面测试全部串行，桌面进程峰值为一，结束后无残留。

与 fbadad4 的四个固定工程逐项对照，RGMII、MultiBoot、VHDL 异步 FIFO、混合语言高级 CDC 的路径数为 30、0、4、16，严格退出码为 5、5、5、3。工程、展开、RTL、时钟、CDC、诊断、摘要和验收 JSON 对象一致，每工程四张 CSV 表逐字节一致。SVG/HTML 的审查颜色、文字、计数和受限报告的路径保留差异是本轮预期变更。

```sh
cmake --build "$BUILD" --config Release --parallel 6
QT_QPA_PLATFORM=offscreen "$BUILD/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
  --protocol-review-test "$SOURCE/examples/smoke/smoke.ocdc.json" --screenshot review.png
"$BUILD/bin/opencdc_tests" 'HTML report contains every section*,Clock review counts*,Schematic of a qualified data path*,Protocol review presentation*'
ctest --test-dir "$BUILD" -C Release --parallel 6 --output-on-failure --no-tests=error
```

本轮保留 Desktop 系统读取阻塞尚未确认根因的边界；用户需要确认原生文件夹选择后的实际恢复情况。构建继续使用临时目录副本，源码保留工作区原位置。未推送 GitHub，未构建其他平台。构建、截图和逐项目对照证据位于发行工作区 protocol-review 目录。
