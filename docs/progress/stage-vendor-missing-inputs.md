# Vivado、Quartus 与 Diamond 工程的缺失输入

基线为本地提交 `ecf1e5f`，OpenCDC 0.96.1，Strict CDC 策略版本 3。Vivado `.xpr`、Quartus `.qpf` 和 Diamond `.ldf` 的独立最小工程均引用缺失的 HDL 和 SDC。基线直接验收返回 5，导出重开后返回 0。

- 三种导入器记录有明确路径的构建 HDL 和可识别的约束文件，包括当前 Vivado 源集、Quartus 版本和 Diamond 实现中尚未出现的文件。Vivado 保留 XDC 的模块作用域，Diamond 保留可读 IPexpress 清单中列出的生成 HDL 路径。
- 缺失的 HDL 报告 `FE-FILE-NOT-FOUND`，缺失或指向目录的 SDC 报告 `CON-OPEN`。直接分析和重开导出项目均会阻断。补齐文件后可以重跑同一份导出配置。
- 对于较早的导出，原厂商工程提供恢复已丢失路径所需的引用。缺失或无法读取的间接 IP 清单仍可能需要从原工程重新生成。

## 本机验证

- macOS 15.3.1 arm64、Apple Clang 17.0.0、Qt 6.8.3 的 Release CTest 757 项全部通过。四种工程格式使用同一组验收用例，覆盖缺失、导出重开、禁用文件、补齐输入和目录路径。
- 107 个固定的真实工程配置完成分析。设计展开、时钟、RTL 与 CDC 结果均与基线一致。包内 CLI 使用原始 Gowin Cam2DVI 工程及两份公开网表，得到同样的 226 条路径与 Strict CDC 结果。
- 从只读挂载的 DMG 运行 GUI 和 CLI，验证了四种格式的目录错误与输入恢复。DMG、应用临时签名及 SHA-256 校验通过。

```sh
ctest --test-dir build/macos-gui -C Release -R 'missing_inputs' --output-on-failure
ctest --test-dir build/macos-gui -C Release --output-on-failure --no-tests=error --parallel 5
cpack --config build/macos-gui/CPackConfig.cmake -C Release -B build/macos-packages
```
