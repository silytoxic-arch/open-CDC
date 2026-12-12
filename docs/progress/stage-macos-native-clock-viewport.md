# macOS 原生时钟图的尺寸验证

在 Cocoa 中，旧测试把独立的 Clock View 从 700 × 490 缩小到 700 × 325，但 Qt 将窗口高度限制为 432。上下分隔条两端的控件布局使画布两次都只有 71 像素高。选中的时钟卡片完整可见，滚动条状态也符合预期，测试却要求两次缩放比例不同。`cf23fda` 和 `e16d77e` 的安装包均能重现。

回归测试现在直接调整时钟图与寄存器列表之间的分隔条，并检查绘图区的实际高度。它验证选中的时钟卡片在缩小后完整可见，有纵向滚动空间且自动适配时无横向滚动，恢复后返回原来的缩放比例。它还验证手动缩放、横向平移以及滚动时的固定列标题。

## 本机验证

macOS 15.3.1 arm64 · Qt 6.10.3 · Release

```sh
cmake --build build --config Release --target opencdc-gui --parallel 5
QT_QPA_PLATFORM=cocoa build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test
QT_QPA_PLATFORM=offscreen build/bin/OpenCDC.app/Contents/MacOS/OpenCDC --clock-topology-test
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --parallel 1 --output-on-failure --no-tests=error
```

- 原生与 offscreen 时钟图测试均已通过。
- 完整 CTest 共 1,101 项通过，用时 68.10 秒。串行验证前后均无 OpenCDC 进程。
