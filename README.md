# OpenCDC 0.96.1 · macOS Apple Silicon

[下载安装包 ZIP](https://github.com/silytoxic-arch/open-CDC/archive/refs/heads/downloads/macos-arm64-20e64c9.zip) · [对应源码](https://github.com/silytoxic-arch/open-CDC/tree/dff743c68eff7531aeed3d7244c46308415ed46d)

这是 macOS arm64 候选版本，构建标识为 `20e64c9`。此分支仅存放安装包和校验值。

## 安装

1. 下载上方完整 ZIP 并解压。保持磁盘映像的 11 个分段在同一文件夹中，保留原文件名。
2. 双击 `OpenCDC-0.96.1-macos-arm64-20e64c9.dmg`。macOS 会自动读取同目录下的十个 `.dmgpart` 文件。
3. 将 OpenCDC 拖入“应用程序”文件夹。命令行工具位于磁盘映像的 `bin` 目录。

如需核对文件，在解压后的文件夹内运行 `shasum -a 256 -c SHA256SUMS`。

## 本版功能

- 检查同步器第一拍被顶层输出直接或间接读取的情况，显示实际采样级数。
- 在原理图和路径详情中区分直连、反相和组合逻辑输出。
- 在 CDC Paths 中输入端口或位号，查找最早观测到的寄存器位所驱动的输出，支持跳转到图中省略的端口声明。
- 改进时钟域图、未检查连接的审阅和工程加载恢复。

## 验证与已知限制

本版本在 macOS arm64 上通过 1,215 项 CTest 检查。某些桌面目录下的工程经 Finder 打开时可能出现文件读取等待。可尝试在 OpenCDC 内打开工程，或在出现“Choose Project Folder…”时选择对应的工程文件夹。对顶层输出的结构检查无法验证外部接口时序。
