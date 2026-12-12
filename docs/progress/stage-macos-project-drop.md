# macOS 工程拖放

在基线 `37c3235` 中，向实际源码视口发送拖入、移动和释放事件，无法打开 OpenCDC 工程。候选版可将单个 OpenCDC 或受支持的厂商工程从 Finder 拖到源码窗格，使用已有的打开流程加载工程、记入最近打开列表并启动分析。

应用在分析空闲时接受工程文件，向拖放发起方返回复制操作并就地读取文件。普通文本、网址、目录、非工程文件、多文件和只允许移动的数据会被忽略。格式错误的清单通过 Messages 提供诊断，当前工程和结果继续保留。选择 Gowin 替换网表仍可使用已有菜单命令。[Qt 拖放操作文档](https://doc.qt.io/qt-6/dnd.html#overriding-proposed-actions)

## 回归验证

自测从源码视口注入 Qt 拖放事件。带中文、空格和 `&` 的大写扩展名符号链接按原入口打开并完成分析，Vivado 示例也通过原有导入流程完成分析。核对最近打开的顺序、分析期间忽略拖入、输入文件仍在原位置，以及错误清单保留上一次分析结果。定向 CTest 8 项和 Cocoa 自测通过。

## 本地 macOS 构建

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。应用版本为 0.96.1，Strict CDC 策略版本为 152。

952 项完整 CTest 全部通过。CLI 与已对照 109 个真实工程配置的构建逐字节一致。

只读挂载 DMG 并完整解包 TGZ。两种本地包均通过 arm64 架构、应用 ad hoc 签名及 SHA-256 校验，并以包内 Cocoa 应用通过工程拖放、最近打开及源码查找回归。

```sh
repo="$PWD/../worktree"
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
QT_QPA_PLATFORM=cocoa "$PWD/build/bin/OpenCDC.app/Contents/MacOS/OpenCDC" \
    --project-drop-test "$repo/examples/smoke/smoke.ocdc.json" "$repo/examples/vivado_project/demo.xpr"
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/project-drop-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/project-drop-packages"
```
