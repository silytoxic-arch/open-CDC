# 阶段 95：Gowin DVI TX 时钟域

0.95.0 增加 Tang Nano 20K HDMI 示例中的 DVI TX 1.0 接口分析。输入是 sipeed/TangNano-20K-example 固定提交 e23949a0a77381b94960cbc4e97a7c5e5ba8d222 的原始 hdmi/hdmi.gprj、相邻 IPC 和 SDC。仓库根目录无通用许可证文件，语料脚本只下载分析。

## 实现与范围

0.94.0 跳过受保护内容后无法解析包装器中的 DVI TX 核和 GSR，报 2 个错误、5 个告警，未执行 CDC 分析。0.95.0 识别 IPC v4、DVI TX 1.0、RGB888、TLVDS、禁用 I/O insertion 的 Verilog 配置。同时核对文件名、模块名和公开包装器的端口及接线。替代模型生成在临时目录，原始工程、约束和源文件保持原样。可读 HDL 继续按原文件分析，未知配置或被修改的包装器会报告 FE-GOWIN-IP。

模型在实际连接的像素时钟捕获 RGB 和 VS/HS/DE，在实际连接的串行时钟表示各 TMDS 数据通道发出数据的依赖。差分时钟输出来自像素时钟。复位端口 I_rst_n 按异步复位处理。模型范围限于接口 CDC，内部 TMDS 编码、DDR 边沿时序和器件全局复位属于厂商实现。端口与时钟依据见 [Gowin IPUG938 第 3.2、3.3、3.5 节](https://www.gowinsemi.com/upload/database_doc/2720/document/69cab0e35c660.pdf)。

## 结果

- 原始工程 38/38 寄存器建域，3 个时钟，0 个分析错误，2 个上游重复声明告警。
- 11 条 CDC 路径中有 6 条像素到串行的路径需要审查，另有 5 条异步输入路径存在风险。原始 SDC 用 create_clock 将 13.468 ns 的像素时钟单独声明，串行时钟由 37.04 ns 的输入经 PLL 生成。OpenCDC 保留这个未知关系。派生时钟正例覆盖明确的 5:1 关系，独立时钟反例覆盖相同频率比例但无派生关系的情况。
- 回归覆盖 RGB、VS/HS/DE 的六组来源、串行数据接收与转发时钟的建域、未知选项、额外明文模块及可读源文件优先级。
- bash tools/ci/sv-corpus.sh <bin-dir> <work-dir> 下载固定提交并检查原始 HDMI 工程的诊断、时钟与 CDC 摘要。
