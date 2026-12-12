# macOS 源码导航内容校验

基线为 `a4a7d1e`。此前在 HFS+ 上进行同长度原地编辑并还原修改时间时，秒级状态变更时间可能也保持一致。源码查看器会把旧内容当作当前版本，继续使用旧的行定位。

有亚秒状态变更时间的本机 APFS 文件继续使用元数据缓存。其他情况下重新核对原始字节，内容相同时沿用已解码的文档。字节变化时使用与分析器共享的解码逻辑，并按解码后内容判断历史行号是否仍有效。历史回退和刷新使用同一检查，内容变更时移除旧行高亮。

## 验证

macOS 15.3.1、Apple Clang 17.0.0、CMake 4.0.2、Qt 6.10.3，arm64 Release，启用 `OPENCDC_WARNINGS_AS_ERRORS`。

```sh
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release -R 'gui\.(source_history|source_search|clock_relation_sources)' --output-on-failure
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
```

旧版原生 Cocoa 在 HFS+ 上复现了旧文本。新版 offscreen 和自包含应用的原生 Cocoa 均通过同 inode、同大小、同 mtime 和同 ctime 的编辑用例，并验证历史回退、显式刷新和未改文件的文档复用。

HFS+ 临时卷完整 CTest 通过 1,093 项。APFS 定向 CTest 通过 4 项，包括时钟关系源码跳转和依赖的 CLI 校验。CLI 二进制和 Colorlight 全工程方向 SVG 与上一阶段逐字节一致。

自包含应用通过 arm64 架构和本地签名校验。通过 Launch Services 冷启动，相隔四秒两次观察到同一主窗口。构建期间对逐字节相同的内部测试报告采用 APFS 克隆，在保留各个文件的路径、内容和修改时间的同时回收重复使用的空间。
