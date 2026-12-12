# 保留 Tcl 集合的已确认时钟身份

基线为本地提交 `d863cd2`，OpenCDC 0.96.1、Strict CDC 策略 113。最小工程在时钟 A 和 B 之间有一条跨域路径。基线拒绝读取已经确认的筛选结果，却把 `[list [get_clocks A] stray_text]` 当成含有一个时钟的集合。根据这个错误计数执行的排他分组删除了唯一一条跨域路径，Strict CDC 返回 0。基线还把 `query_collection -list_format` 返回的带空格名称拆成两个成员，可能触发不符合设计意图的条件。

策略 114 让 Quartus 集合命令读取已确认的成员和可验证的物理身份。按名称和周期筛选、计算集合大小、遍历和合并时使用相同的已确认成员。已确认的空集合继续返回零。格式化的列表保持每个名称的边界。混入非对象元素的时钟列表触发 `CON-TCL-CLOCK-COLLECTION`，后续条件保留待核验状态。采用混合列表的时钟分组、主时钟和 I/O 时钟选择也会报告该诊断。

回归覆盖已知与无法证明的物理筛选、空集合、去重、带空格的名称、混合列表、二次查询、直接分组、周期与 I/O 时钟选择。BUFR 正例通过物理身份读取 40 ns 周期并按活动单位返回 40,000 ps。名称被后续声明复用后，原先保存的物理成员仍须核验，相关路径继续可见。

## 真实工程复现

使用 MiSTVGA 提交 `6de2899da398524183b22484d996498793a50589` 的 Quartus 工程 `fpga/a5gx/a5gx_mistvga.qpf`。顶层为 `a5gx_mistvga_top`，器件为 Arria V `5AGXFB3H4F35C4`。在临时副本中用下面的片段替换原板级异步分组，其他 HDL 与 SDC 沿用原输入。[上游许可证](https://github.com/ianhan/MiSTVGA/blob/6de2899da398524183b22484d996498793a50589/LICENSE)

```tcl
set clocks [list [get_clocks clk_50] stray_text]
if {[get_collection_size $clocks] == 1} {
    set_clock_groups -logically_exclusive -group clk_50 -group pci_clk
}
```

策略 113 只报告 259 条路径。策略 114 在第 2 行报告 `CON-TCL-CLOCK-COLLECTION` 和 `CON-TCL-DEFERRED-CONDITION`，恢复 51 条关系未知的 `clk_50` 到 `pci_clk` 路径。原有 259 条路径的指纹、时钟端点和关系逐项一致。两版工程退出码均为 3。

对比固定 SystemVerilog 和 VHDL 语料中的 109 个原始工程配置。诊断、时钟分析、CDC 报告、验收判定和建议 SDC 均与策略 113 基线一致。两版的 `CDC-UNDRIVEN` 均为 2,856 条。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。启用警告即错误的 Release 构建通过，932 项 CTest 全部通过。CPack 的 TGZ 阶段在重新签名 Qt 框架时失败。压缩包改用从只读挂载且已签名的 DMG 复制安装树的方式生成，逐项比对 233 个归档成员的内容、权限和符号链接。 完整解包遇到写入错误，随后以流式方式核对了整个归档，并单独解包运行 CLI。用只读 DMG 中的 CLI 和 Cocoa GUI 验证 12 个专项用例，两个文件均通过 SHA-256 校验。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 6
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/tcl-confirmed-collections-packages"
env COPYFILE_DISABLE=1 tar -C "$dmg_root" -czf "$archive" -s "|^\\./|OpenCDC-0.96.1-macos-arm64/|" ./bin ./share ./OpenCDC.app
```
