# macOS 路径时序依据

基线 `de81820` 的 Cocoa 路径详情把路径的异步分类和时钟对的未知原因拼在同一行。`compound_waiver_shared` 复现中，两个独立时钟之间的关系未知，分别覆盖 setup 和 hold 的端点例外使该路径按异步分析。基线的 **Timing exception** 列及悬停只显示约束文件的简写。

当两个关系有差异时，详情分别显示 **Path clock relation** 和 **Clock-pair relation**，并把时钟模型的原因附在时钟对关系上。已应用的时序例外显示完整约束位置，setup 和 hold 条款各占一行。表格悬停也可查看完整文本。无法确认覆盖的端点例外单独显示，并可跳到原约束行。

## 回归验证

- `compound_waiver_shared` 验证异步路径和未知时钟对，以及不同文件中的 setup、hold 两条约束。包含 ` and ` 的文件名保留为一个完整位置。
- `endpoint_evidence_split_mixed` 验证同一总线中已确认和待确认的两条路径各自显示证据。待确认行打开原 XDC 并高亮对应行。
- `combined_exception_split` 验证多条按位例外共同覆盖时显示时钟对关系，详情保留合并覆盖的分析说明。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

9 项定向 CTest、3 组 Cocoa 自测和完整 956 项 CTest 均通过。CLI 与已对照 109 个真实工程配置的构建逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两种本机包均通过 arm64 架构、应用 ad hoc 签名及 SHA-256 校验。各包的 Cocoa 应用均通过上述三组路径时序依据回归。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
for case in compound_waiver_shared endpoint_evidence_split_mixed combined_exception_split; do
    QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
        --path-evidence-test "$PWD/build/tests/strict_cdc_check/$case.ocdc.json"
done
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/path-evidence-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/path-evidence-packages"
```
