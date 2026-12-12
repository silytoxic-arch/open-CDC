# macOS 离线依赖补丁加载

以 `b204610` 为基线。无 Git 元数据的依赖归档解包在另一个 Git 工作树中时，Git 会从父工作树计算路径前缀。基线对归档运行反向检查时跳过了两份 slang 补丁涉及的文件，返回码却显示检查成功，CMake 因此误判补丁已应用。现在正向应用和反向检查都显式使用依赖源码目录。 [Git apply 的子目录规则](https://git-scm.com/docs/git-apply)

## 构建回归

`build.dependency_patches` 使用独立测试仓库检查含空格路径下的源码归档与嵌套 Git 检出。测试覆盖首次应用、继承外部 Git 工作树环境、重复应用以及不兼容补丁。测试核对两份目标文件的内容，确认归档未生成 Git 元数据、父工作树文件未被修改、不兼容补丁未部分写入。同一夹具在基线会因补丁被跳过而失败。Homebrew Git 2.51.0 和 Apple Git 2.39.5 均通过定向测试。

本机分别以固定的 slang v12.0 Git 检出和从同一提交 `545f88b2ed3a2d20325fbd17413af177a6bca72f` 导出的完整源码归档运行 CMake。归档位于另一个 Git 工作树中的含空格目录。归档首次配置应用两份补丁，与 Git 检出中对应的四份源码逐字节一致。重复配置识别已应用的补丁。

## 本机构建

macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.8.3。使用已缓存的其他依赖执行离线 Release 构建，并启用警告即错误。安装包使用归档配置产生的 CLI 与桌面应用。Strict CDC 策略为 193。

归档配置重新编译了 slang 及依赖其头文件的 OpenCDC 前端。生成的 CLI 与上一版使用 Git 检出构建的 DMG 中的 CLI 逐字节一致。

用两种构建的 CLI 对照 109 个固定工程配置，诊断、时钟分析、跨域路径、建议 SDC 和验收结论均一致，两版各有 1,352 条未驱动诊断。

原始 SystemVerilog 和 VHDL 语料脚本均返回 0，分别记录 65 项和 49 项通过。

完整 CTest 通过 997 项。DMG 通过镜像完整性、SHA-256、应用签名、arm64 架构与系统 Tcl 链接检查。包内提供更新后的离线依赖说明。CLI 与原生桌面应用均通过同域正例，并对位选反例报告一条跨域阻断。最低部署目标为 macOS 15.0。

首次打包后，磁盘空间不足中断了桌面冒烟验证和测试目录恢复。五份既有回归 JSON 经逐字节核对后进行了文件系统透明压缩。恢复了原测试目录，重新生成了可重建的本地静态库，重新链接的 CLI 和桌面可执行文件的校验值与恢复前一致。随后在同一 DMG 上完成剩余验证。

```sh
build_dir=../macos-local/build
export LC_ALL=en_US.UTF-8
export GIT_ALLOW_PROTOCOL=file
cmake -S . -B "$build_dir" -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
  -DFETCHCONTENT_SOURCE_DIR_SLANG="$slang_archive"
cmake --build "$build_dir" --config Release --parallel 4
ctest --test-dir "$build_dir" -C Release --parallel 5 --output-on-failure --no-tests=error
GIT_ALLOW_PROTOCOL=file bash tools/ci/sv-corpus.sh "$build_dir/bin" ../../corpus-sv
GIT_ALLOW_PROTOCOL=file bash tools/ci/vhdl-corpus.sh "$build_dir/bin" ../../corpus-vhdl
```
