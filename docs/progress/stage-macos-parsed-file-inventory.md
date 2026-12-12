# 已解析文件清单中的真实文件

宏展开使用的内部缓冲区被 Slang 的 getFullPath 返回为相对虚拟名称，例如 <unnamed_buffer0>。OpenCDC 原先只检查路径非空，因而把这些名称放入 parsedFiles，桌面和 JSON 将其当成文件展示。

本次使清单收集与现有输入文件保护逻辑一致，只收集解析后具有绝对路径的文件。磁盘源文件、头文件及编码转换后的文件缓冲区具有解析后的绝对路径，内部命令行宏缓冲区没有。判断不依赖文件名文本，因此真实文件名即使是 <unnamed_buffer0> 仍会保留。

此改动只调整文件清单，验收策略仍为 277。不会删除虚拟缓冲区本身，宏展开和诊断继续使用原来的 SourceManager。

## 本机验证

macOS 15.3.1 arm64，Qt 6.10.3，部署目标 14.0。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release -R 'Parsed file inventory|cli.strict_cdc_check' --output-on-failure
ctest --test-dir build -C Release --parallel 6 --output-on-failure --no-tests=error
```

单元测试在绝对路径和相对路径输入下，以命令行宏启用模块，并包含真实文件 <unnamed_buffer0>。清单必须精确包含两个磁盘文件。CLI 的 -I、-D 用例同样确认只列出源文件和 settings.svh，正常两拍严格返回 0，第一拍输出返回 5，CDC-002。

与版本 c73e5ba 对照 RGMII、MultiBoot、VHDL 异步 FIFO 和混合语言高级 CDC。RGMII 的清单从 23 项变为 17 项，删除 6 个虚拟名称；其他三个工程的文件清单未变。排除这类清单差异后，工程信息、展开、RTL、时钟、CDC、摘要、诊断和验收结果一致。路径数为 30、0、4、16，严格退出码为 5、5、5、3。

此前桌面目录访问偶发超时仍未查明根因，本次没有修改文件系统访问。

全量 CTest 1,123 项全部通过，用时 47.63 秒。163 项桌面测试串行执行，采样进程峰值为 1，结束后无残留桌面测试进程。
