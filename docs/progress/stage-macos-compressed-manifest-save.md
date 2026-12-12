# macOS 保存 APFS 压缩文件

桌面端可以原地保存 APFS 压缩的工程清单。命令行强制导入可以覆盖压缩清单，报告导出也可原子替换单链接压缩文件。写权限单独校验，写入器以只读方式读取压缩原件的元数据，然后在同一目录暂存新内容，写入完成后发布。

成功保存生成普通未压缩文件，保留所有者、所属组、访问模式、ACL 和普通扩展属性。报告的多硬链接和管道仍沿用原有的直接写入语义。Apple 的元数据复制接口在未请求数据时会排除隐藏的压缩载荷。[Apple copyfile 源码](https://raw.githubusercontent.com/apple-oss-distributions/copyfile/main/copyfile.c)

## 复现和回归

在 APFS 上用 `ditto --hfsCompression` 创建真实压缩清单。基线强制导入返回 `PRJ-WRITE`，覆盖压缩报告时遇到写入失败会将原文件截断为零字节并清除压缩标记。系统调用探针确认仅以写入方式打开压缩文件就会解除压缩。

候选版在操作系统将输出长度限制为零后，保留原工程和原报告的 SHA-256 与压缩标记。取消限制后，两者均可保存为有效 JSON，目标保留 `0640` 模式、测试 ACL 和用户扩展属性。桌面工程编辑自测会保存、重开并核对修改后的压缩工程。测试会核对压缩标记，在无法生成真实压缩文件的卷上跳过该场景。

通过 ACL 禁止写入压缩工程后，强制导入报告权限错误。原文件的 inode、压缩标记和 SHA-256 均保持一致，目录中也没有遗留暂存文件。

## 本地 macOS 构建与验证

macOS 15.3.1 arm64，Apple Clang 17.0.0，CMake 4.0.2，Qt 6.8.3。Release 构建启用警告即错误。936 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

将候选版与基线对照了 109 个固定 HDL 工程配置。分析退出码、诊断、展开、RTL、CDC、时钟模型、Strict CDC 判定和建议约束全部一致。

只读挂载 DMG 并完整解包 TGZ，校验 arm64、本地 ad hoc 签名和 SHA-256。两个包的 CLI 都通过压缩工程和报告的失败回归及成功替换检查，桌面应用在 Cocoa 下通过工程保存和重开自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/compressed-manifest-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/compressed-manifest-packages"
```
