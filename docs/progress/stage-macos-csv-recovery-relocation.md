# macOS CSV 输出目录迁移后的恢复

新生成的 CSV 恢复记录保存输出目录的路径、目录 inode 和卷 UUID。原目录在同一卷上改名或移动后，CLI 和桌面端均可从新位置恢复。原卷也可重新挂载到新的路径，设备号变化时由卷 UUID 识别。卷无法提供 UUID 时，使用记录中的设备号。

目录内的报告目标按相对路径定位，目录外的目标继续使用原来的绝对路径。恢复还会核对每张表及暂存文件的身份与数据状态。目录被替换、文件被移动到另一个目录或链接指向发生变化时，恢复会报告不匹配并保留记录。旧版恢复记录仍可在原位置使用。

## 复现与回归

基线在发布两张表后被强制终止。用同卷换名移动整个输出目录，目录 inode 保持相同，运行恢复却因路径不一致而退出。

回归用例移动整个输出目录，覆盖指向子目录的相对链接、指向目录外的绝对链接和旧位置的新文件。恢复保留链接，清理登记的备份与暂存，旧位置的文件保持原样。另将文件及记录逐个移入原路径的另一个目录，验证即使文件 inode 和路径都保留，恢复也会拒绝并保持字节与记录一致。旧版记录在原位置继续通过测试。

临时 APFS 和 Journaled HFS+ 磁盘映像均验证了重新挂载到不同路径后的恢复。两个测试的设备号都发生变化，原挂载位置由另一卷占用，两卷上的无关内容保持原样。另用上一版本的真实二进制生成旧格式记录，验证本轮二进制可以在原目录恢复。

本机另验证了迁移后改指报告链接时拒绝恢复、恢复原链接后成功回滚，以及迁移后保留已全部发布的表。ExFAT 映像的逐表首次导出和覆盖也通过验证。

## 本地 macOS 构建与验证

使用 macOS 15.3.1 arm64、Apple Clang 17.0.0、CMake 4.0.2 和 Qt 6.8.3 构建 Release，启用警告即错误。936 项本机 CTest 全部通过。软件版本为 0.96.1，Strict CDC 策略为 152。

最终 CLI 的 109 个 HDL 工程配置与基线一致，包括退出码、诊断、展开、RTL、CDC、时钟分析、Strict CDC 判定和建议约束。

只读挂载 DMG 并完整解包 TGZ。两个包均通过 arm64、应用 ad hoc 签名和 SHA-256 校验。两份包内的 CLI 都重新执行了目录迁移与目录替换回归，桌面端在 Cocoa 下通过恢复入口和正常导出自测。

```sh
LC_ALL=en_US.UTF-8 cmake --build build --config Release --parallel 5
LC_ALL=en_US.UTF-8 ctest --test-dir build -C Release --output-on-failure --no-tests=error --parallel 5
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G DragNDrop -B "$PWD/csv-relocation-packages"
LC_ALL=en_US.UTF-8 cpack --config build/CPackConfig.cmake -C Release -G TGZ -B "$PWD/csv-relocation-packages"
```
